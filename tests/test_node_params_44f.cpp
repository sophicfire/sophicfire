// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44F (docs/commands/batch44_plan.md): saved nodes ("My Nodes") with a parameter panel (inner inputs exposed with
// labels, groups, descriptions, ranges and defaults; round trip through the kind file; describe_node's JSON), versions
// (earlier versions kept in the file, a graph saved with one opens as it was, the update), graphs and kind files from
// before 44F, template display (not baked, not an output), reroute points as a wire's bends, build answers without
// "gone" for outputs still there, and the kind lookup table with concept words ranked first.
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/NodeGuides.h"
#include "core/NodeKindLookup.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphMeasure.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/ScriptNode.h"
#include "core/nodes/Subnet.h"
#include "core/nodes/WireDots.h"
#include "testing.h"

using namespace dn::nodes;
namespace fs = std::filesystem;

namespace {

struct Run44f {
    dn::Document model;
    Graph g;
    EvalContext ctx;
    Run44f() { ctx.model = &model; }
    void run()
    {
        Evaluator ev(g);
        ev.runAll(ctx);
    }
    double first(NodeId id, size_t o = 0)
    {
        const NodeState* s = g.state(id);
        if (!s || o >= s->outputs.size() || s->outputs[o].empty()) return NAN;
        const auto c = convert(s->outputs[o][0], Type::Number);
        return c && c->asNumber() ? *c->asNumber() : NAN;
    }
};

// Inside: slider S (1..10, 3) -> expression "x*<k>" -> Addition (A from it, B 1) -> out. Outside: the subnet -> "x" expression.
struct Made {
    NodeId sub = 0, slider = 0, expr = 0, add = 0, after = 0;
};
Made makeScaled(Graph& g, const char* times = "x*2")
{
    Made m;
    m.slider = g.add("slider", 0, 0);
    g.setValue(m.slider, "Min", {Value::number(1)});
    g.setValue(m.slider, "Max", {Value::number(10)});
    g.setValue(m.slider, "Value", {Value::number(3)});
    g.setProp(m.slider, "name", "Size");
    m.expr = g.add("expression", 240, 0);
    g.setValue(m.expr, "Expression", {Value::text(times)});
    m.add = g.add("math.add", 480, 0);
    g.setValue(m.add, "B", {Value::number(1)});
    m.after = g.add("expression", 720, 0);
    g.setValue(m.after, "Expression", {Value::text("x")});
    g.connect(m.slider, "Value", m.expr, "x");
    g.connect(m.expr, "Result", m.add, "A");
    g.connect(m.add, "Result", m.after, "x");
    m.sub = makeSubnet(g, {m.slider, m.expr, m.add}, "Scaled");
    return m;
}

std::vector<AssetParam> twoParams(const Made& m)
{
    AssetParam size;
    size.node = m.slider;  // port left out: a slider's Value
    size.label = "Size";
    size.name = "Size";
    size.group = "Shape";
    size.description = "How big, before the offset";
    AssetParam offset;
    offset.node = m.add;
    offset.port = "B";
    offset.name = "Offset";
    offset.group = "Shape";
    offset.description = "Added at the end";
    offset.ranged = true;
    offset.min = -5;
    offset.max = 5;
    return {size, offset};
}

fs::path freshFolder(const char* name)
{
    const fs::path folder = fs::temp_directory_path() / name;
    std::error_code ec;
    fs::remove_all(folder, ec);
    return folder;
}

}  // namespace

TEST(params_44f_exposed_round_trip)
{
    const fs::path folder = freshFolder("dnurbs-44f-params");
    Run44f s;
    const Made m = makeScaled(s.g);
    CHECK(m.sub != 0);
    s.run();
    CHECK(std::abs(s.first(m.after) - 7) < 1e-9);
    // The candidates: the slider's Value first, then Addition's B (and not the slider's Min / Max, nor linked inputs).
    Graph inner;
    CHECK(innerGraphOf(s.g, m.sub, inner));
    const auto cands = assetParamCandidates(inner);
    CHECK(!cands.empty() && cands[0].node == m.slider && cands[0].port == "Value" && cands[0].ranged && cands[0].min == 1 && cands[0].max == 10);
    bool hasB = false, hasLinked = false, hasMin = false;
    for (const AssetParam& c : cands) {
        hasB = hasB || (c.node == m.add && c.port == "B");
        hasLinked = hasLinked || (c.node == m.add && c.port == "A") || (c.node == m.expr && c.port == "x");
        hasMin = hasMin || (c.node == m.slider && c.port == "Min");
    }
    CHECK(hasB && !hasLinked && !hasMin);

    auto asset = assetFromSubnet(s.g, m.sub);
    CHECK(asset.has_value());
    std::vector<AssetParam> params = twoParams(m);
    std::string why;
    CHECK(resolveAssetParams(inner, asset->ports, params, &why));
    CHECK(params[0].port == "Value" && params[0].type == Type::Number && params[0].ranged && params[0].min == 1 && params[0].max == 10);
    CHECK(params[0].defaults.size() == 1 && *params[0].defaults[0].asNumber() == 3);
    CHECK(params[1].defaults.size() == 1 && *params[1].defaults[0].asNumber() == 1);
    // Refused: a linked input, a missing node, a name taken twice.
    {
        std::vector<AssetParam> bad = twoParams(m);
        bad[1].port = "A";
        CHECK(!resolveAssetParams(inner, asset->ports, bad, &why) && why.find("linked") != std::string::npos);
        bad = twoParams(m);
        bad[1].node = 9999;
        CHECK(!resolveAssetParams(inner, asset->ports, bad, &why));
        bad = twoParams(m);
        bad[1].name = "Size";
        CHECK(!resolveAssetParams(inner, asset->ports, bad, &why));
    }
    asset->params = params;
    asset->description = "Scales and offsets";
    const std::string key = saveAsset(folder.string(), *asset, &why);
    CHECK(key == "user:My Nodes/Scaled");
    // The kind: the parameters after the Subnet Inputs (none here), with their defaults.
    const NodeKind* k = findKind(key);
    CHECK(k && k->inputs.size() == 2 && k->inputs[0].name == "Size" && k->inputs[1].name == "Offset");
    CHECK(k && k->inputs[0].defaults.size() == 1 && *k->inputs[0].defaults[0].asNumber() == 3);
    // The file round trip keeps every field.
    SubnetAsset back;
    CHECK(readAssetFile(writeAssetFile(*assetOf(key)), back, &why));
    CHECK(back.params.size() == 2 && back.params[0] == assetOf(key)->params[0] && back.params[1] == assetOf(key)->params[1]);
    CHECK(back.params[1].group == "Shape" && back.params[1].description == "Added at the end" && back.params[1].min == -5);
    // Used: the defaults give what the subnet gave; set, in range, out of range (kept in it).
    CHECK(useAsset(s.g, m.sub, key));
    CHECK(s.g.node(m.sub)->prop(kAssetVersionProp) == "1");
    s.run();
    CHECK(std::abs(s.first(m.after) - 7) < 1e-9);
    s.g.setValue(m.sub, "Size", {Value::number(5)});
    s.run();
    CHECK(std::abs(s.first(m.after) - 11) < 1e-9);
    s.g.setValue(m.sub, "Offset", {Value::number(40)});
    s.run();
    CHECK(std::abs(s.first(m.after) - 15) < 1e-9);  // 5*2 + 5 (Offset kept to its max)
    // A parameter can be fed by a wire too.
    const NodeId num = s.g.add("number", -300, 0);
    s.g.setValue(num, "Value", {Value::number(2)});
    s.g.connect(num, "Value", m.sub, "Size");
    s.run();
    CHECK(std::abs(s.first(m.after) - 9) < 1e-9);
    // describe_node's JSON: the parameters by group, with label, range, default, description.
    const std::string desc = assetDescriptionJson(key);
    const auto o = dn::json::parse(desc);
    CHECK(o && o->isObject() && o->num("version") == 1);
    const auto* groups = o ? o->get("parameters") : nullptr;
    CHECK(groups && groups->isArray() && groups->items.size() == 1 && groups->items[0].str("group") == "Shape");
    const auto* ps = groups && !groups->items.empty() ? groups->items[0].get("params") : nullptr;
    CHECK(ps && ps->items.size() == 2 && ps->items[0].str("name") == "Size" && ps->items[0].num("min") == 1 && ps->items[0].num("max") == 10);
    CHECK(ps && ps->items.size() == 2 && ps->items[1].str("what") == "Added at the end" && ps->items[1].str("default") == "1");
    // Read back from the folder (as at start-up).
    const auto packs = loadNodePacks(folder.string(), {});
    CHECK(!packs.empty() && packs[0].problems.empty());
    CHECK(assetOf(key) && assetOf(key)->params.size() == 2);
    std::error_code ec;
    fs::remove_all(folder, ec);
}

TEST(params_44f_versions_and_old_graphs)
{
    const fs::path folder = freshFolder("dnurbs-44f-versions");
    Run44f s;
    const Made m = makeScaled(s.g);
    auto asset = assetFromSubnet(s.g, m.sub);
    Graph inner;
    CHECK(innerGraphOf(s.g, m.sub, inner));
    std::vector<AssetParam> params = twoParams(m);
    std::string why;
    CHECK(resolveAssetParams(inner, asset->ports, params, &why));
    asset->params = params;
    asset->name = "Scaled Twice";
    const std::string key = saveAsset(folder.string(), *asset, &why);
    CHECK(useAsset(s.g, m.sub, key));
    s.g.setValue(m.sub, "Offset", {Value::number(2)});
    s.run();
    CHECK(std::abs(s.first(m.after) - 8) < 1e-9);  // 3*2 + 2
    const std::string savedV1 = writeGraph(s.g);
    CHECK(savedV1.find("\"asset.version\": \"1\"") != std::string::npos);

    // Version 2: x*3 inside, and Offset renamed Shift.
    Run44f t;
    const Made m2 = makeScaled(t.g, "x*3");
    auto v2 = assetFromSubnet(t.g, m2.sub);
    Graph inner2;
    CHECK(innerGraphOf(t.g, m2.sub, inner2));
    std::vector<AssetParam> p2 = twoParams(m2);
    p2[1].name = "Shift";
    CHECK(resolveAssetParams(inner2, v2->ports, p2, &why));
    v2->params = p2;
    v2->name = "Scaled Twice";
    CHECK(saveAsset(folder.string(), *v2, &why) == key);
    CHECK(assetVersion(key) == 2);
    CHECK(assetOf(key)->history.size() == 1 && assetOf(key)->history[0].version == 1);
    CHECK(findKind(assetVersionKey(key, 1)) != nullptr);
    CHECK(kindPrivate(assetVersionKey(key, 1)));  // not listed in the library or nodes_kinds
    int v = 0;
    CHECK(assetBaseKey(assetVersionKey(key, 1), &v) == key && v == 1);

    // As at the next start: the kinds read from the folder (the history with them).
    const auto packs = loadNodePacks(folder.string(), {});
    CHECK(!packs.empty() && packs[0].problems.empty() && findKind(assetVersionKey(key, 1)));

    // The graph saved with version 1 opens as it was: version 1's kind, its Offset value and link kept, its result.
    Run44f old;
    CHECK(readGraph(savedV1, old.g, &why));
    CHECK(old.g.node(m.sub) && old.g.node(m.sub)->kind == assetVersionKey(key, 1));
    old.run();
    CHECK(std::abs(old.first(m.after) - 8) < 1e-9);
    const auto stale = staleAssetNodes(old.g);
    CHECK(stale.size() == 1 && stale[0].id == m.sub && stale[0].from == 1 && stale[0].to == 2 && stale[0].base == key);
    // Saved again as it is, it stays on version 1 (and still opens so).
    Run44f again;
    CHECK(readGraph(writeGraph(old.g), again.g) && again.g.node(m.sub)->kind == assetVersionKey(key, 1));
    // The update: version 2's kind (x*3; Shift at its default 1; the link out kept).
    CHECK(updateAssetNode(old.g, m.sub));
    CHECK(old.g.node(m.sub)->kind == key && old.g.node(m.sub)->prop(kAssetVersionProp) == "2");
    CHECK(old.g.linkInto(m.after, "x").has_value());
    CHECK(staleAssetNodes(old.g).empty());
    old.run();
    CHECK(std::abs(old.first(m.after) - 10) < 1e-9);  // 3*3 + 1
    CHECK(!updateAssetNode(old.g, m.sub));             // nothing more to update

    // A graph from before 44F (no version stamp) opens on the latest version, as before.
    std::string unstamped = savedV1;
    const std::string stamp = "\"asset.version\": \"1\"";
    const size_t at = unstamped.find(stamp);
    unstamped.replace(at, stamp.size(), "\"asset.note\": \"x\"");
    Run44f pre;
    CHECK(readGraph(unstamped, pre.g, &why) && pre.g.node(m.sub)->kind == key && staleAssetNodes(pre.g).empty());

    // A kind file from before 44F (no params, no history) reads; one written without them has no such keys.
    SubnetAsset plain;
    plain.name = "Plain";
    plain.graph = writeGraph(Graph{}, 0);
    const std::string text = writeAssetFile(plain);
    CHECK(text.find("\"params\"") == std::string::npos && text.find("\"history\"") == std::string::npos);
    SubnetAsset back;
    CHECK(readAssetFile(text, back, &why) && back.params.empty() && back.history.empty());

    // At most kAssetHistory earlier versions kept.
    for (int i = 0; i < kAssetHistory + 2; ++i) {
        SubnetAsset next = *assetOf(key);
        next.history.clear();
        Graph gi;
        readGraph(next.graph, gi);
        gi.setValue(m2.expr, "Expression", {Value::text("x*" + std::to_string(4 + i))});
        next.graph = writeGraph(gi, 0);
        CHECK(saveAsset(folder.string(), next, &why) == key);
    }
    CHECK(int(assetOf(key)->history.size()) == kAssetHistory);
    std::error_code ec;
    fs::remove_all(folder, ec);
}

TEST(params_44f_template_dots_and_changes)
{
    Run44f s;
    // Template display: not baked by default, not among the outputs answers report.
    const NodeId a = s.g.add("number", 0, 0);
    const NodeId b = s.g.add("expression", 240, 0);
    s.g.setValue(b, "Expression", {Value::text("x+1")});
    s.g.connect(a, "Value", b, "x");
    const NodeId c = s.g.add("number", 0, 200);
    s.run();
    CHECK(bakeNodes(s.g, {}).size() == 3);
    s.g.setProp(c, "display.template", "1", false);
    const auto baked = bakeNodes(s.g, {});
    CHECK(baked.size() == 2 && std::find(baked.begin(), baked.end(), c) == baked.end());
    bool watchesC = false;
    for (const auto& [id, port] : watchedOutputs(s.g)) watchesC = watchesC || id == c;
    CHECK(!watchesC);
    CHECK(bakeNodes(s.g, {c}).size() == 1);  // asked for by id, it is baked

    // Build answers: an output that is no longer among the last nodes but did not change is not reported "gone".
    const auto before = measureWatched(s.g);
    CHECK(!before.empty());
    const NodeId d = s.g.add("expression", 480, 0);
    s.g.setValue(d, "Expression", {Value::text("x*10")});
    s.g.connect(b, "Result", d, "x");
    s.run();
    const auto lines = changeLines(before, measureWatched(s.g), &s.g);
    bool gone = false, newLine = false;
    for (const std::string& l : lines) {
        gone = gone || l.find("gone") != std::string::npos || l.find("removed") != std::string::npos;
        newLine = newLine || l.find("new") != std::string::npos;
    }
    CHECK(!gone && newLine);
    // Without the graph (as before): still "gone"; a node deleted: "removed".
    bool oldGone = false;
    for (const std::string& l : changeLines(before, measureWatched(s.g))) oldGone = oldGone || l.find("gone") != std::string::npos;
    CHECK(oldGone);
    const auto before2 = measureWatched(s.g);
    s.g.remove(d);
    s.run();
    bool removed = false;
    for (const std::string& l : changeLines(before2, measureWatched(s.g), &s.g)) removed = removed || l.find("removed") != std::string::npos;
    CHECK(removed);

    // Reroute points: two dots on b's wire into e; the value passes; a file round trip; dissolving keeps the wire.
    const NodeId e = s.g.add("expression", 600, 0);
    s.g.setValue(e, "Expression", {Value::text("x*2")});
    s.g.connect(b, "Result", e, "x");
    s.g.setValue(a, "Value", {Value::number(4)});
    s.run();
    CHECK(std::abs(s.first(e) - 10) < 1e-9);
    const Link wire = *s.g.linkInto(e, "x");
    const auto dots = addDots(s.g, wire, {{300, 80}, {450, 80}});
    CHECK(dots.size() == 2);
    CHECK(s.g.linkInto(e, "x") && s.g.linkInto(e, "x")->from == dots[1]);
    CHECK(s.g.linkInto(dots[1], "In") && s.g.linkInto(dots[1], "In")->from == dots[0]);
    CHECK(s.g.linkInto(dots[0], "In") && s.g.linkInto(dots[0], "In")->from == b);
    s.run();
    CHECK(std::abs(s.first(e) - 10) < 1e-9);
    Graph read;
    CHECK(readGraph(writeGraph(s.g), read) && read.linkInto(e, "x") && read.linkInto(e, "x")->from == dots[1]);
    // Taking the first one away keeps the wire through the second; then the second: straight from b again.
    const auto past = linksPastDots(s.g, {dots[0]});
    CHECK(past.size() == 1 && past[0].from == b && past[0].to == dots[1]);
    CHECK(dissolveDots(s.g, {dots[0], a}) == 1);  // a is not a dot: left alone
    CHECK(s.g.node(a) && s.g.linkInto(dots[1], "In") && s.g.linkInto(dots[1], "In")->from == b);
    CHECK(dissolveDots(s.g, {dots[1]}) == 1);
    CHECK(s.g.linkInto(e, "x") && s.g.linkInto(e, "x")->from == b && s.g.linkInto(e, "x")->out == "Result");
    s.run();
    CHECK(std::abs(s.first(e) - 10) < 1e-9);
    // A dot feeding two inputs, both kept.
    const NodeId f = s.g.add("expression", 600, 200);
    s.g.setValue(f, "Expression", {Value::text("x")});
    const auto one = addDots(s.g, *s.g.linkInto(e, "x"), {{400, 100}});
    s.g.connect(one[0], "Out", f, "x");
    CHECK(linksPastDots(s.g, one).size() == 2);
}

TEST(params_44f_kind_lookup_ranking)
{
    // Every key in the table and the concept words is a kind there is.
    for (const dn::KindLookupRow& r : dn::kindLookupTable())
        for (const char* k : r.kinds) {
            const bool there = findKind(k) != nullptr;
            if (!there) std::printf("  missing kind in the table: %s\n", k);
            CHECK(there);
        }
    for (const auto& [words, k] : dn::kindConcepts()) {
        const bool there = findKind(k) != nullptr;
        if (!there) std::printf("  missing kind for '%s': %s\n", words, k);
        CHECK(there);
    }
    // Concept words put their kind first.
    const std::vector<std::pair<const char*, const char*>> want = {
        {"construct plane", "plane"},  {"Construct Plane", "plane"},    {"cross product", "vec.cross"},    {"dot product", "vec.dot"},
        {"rectangle", "curve.rect"},   {"rectangles", "curve.rect"},    {"xy plane", "vec.plane.xy"},      {"construct point", "point"},
        {"unit z", "vec.z"},           {"set length", "vec.amplitude"}, {"deconstruct point", "vec.deconstruct"},
        {"series", "list.series"},     {"list item", "list.item"},      {"number slider", "slider"},       {"polar array", "xf.array.polar"},
        {"divide curve", "crv.divide"}, {"circle", "crv.circle"},       {"extrude", "sf.extrude"},         {"move", "xf.move"},
        {"construct-vector", "vector"}, {"toggle", "boolean"},          {"bounding box", "srf.bbox"}};
    int firsts = 0;
    for (const auto& [q, key] : want) {
        const auto hits = dn::searchNodeKinds(q);
        const bool ok = !hits.empty() && hits[0].kind->key == key;
        if (!ok) std::printf("  '%s' -> %s (want %s)\n", q, hits.empty() ? "nothing" : hits[0].kind->key.c_str(), key);
        firsts += ok ? 1 : 0;
    }
    CHECK(firsts == int(want.size()));
    // A longer query holding concept words lifts that kind into the first three.
    const auto hits = dn::searchNodeKinds("cross product of two vectors");
    bool top3 = false;
    for (size_t i = 0; i < hits.size() && i < 3; ++i) top3 = top3 || hits[i].kind->key == "vec.cross";
    CHECK(top3);
    // The table's text names kinds and concept words.
    const std::string text = dn::kindLookupText();
    CHECK(text.find("plane (Plane)") != std::string::npos && text.find("cross product = vec.cross") != std::string::npos);
    CHECK(dn::kindForConcept("  Cross   Product ") == "vec.cross" && dn::kindForConcept("nothing like it").empty());
}
