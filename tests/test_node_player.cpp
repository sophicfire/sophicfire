// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 22, node player card (docs/commands/nodes.md, 第二步): NodePlayer run with typed answers, the Python script
// node, node kinds saved as files and node packs.
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/Player.h"
#include "core/nodes/ScriptNode.h"
#include "testing.h"

using namespace dn::nodes;
namespace fs = std::filesystem;

namespace {

void ensureRegistryNodes()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

fs::path scratch(const std::string& name)
{
    const fs::path p = fs::temp_directory_path() / ("dnurbs_node_player_" + name);
    std::error_code ec;
    fs::remove_all(p, ec);
    fs::create_directories(p);
    return p;
}

Data N(double v) { return {Value::number(v)}; }

// Slider (0..10, 5) -> Circle's Radius -> ExtrudeCrv (Distance 10).
Graph cylinderGraph()
{
    Graph g;
    const NodeId slider = g.add("slider", 0, 0), circle = g.add("cmd:curve.circle", 200, 0), dist = g.add("number", 0, 200);
    const NodeId extrude = g.add("cmd:surface.extrude_crv", 400, 0);
    g.setValue(dist, "Value", N(10));
    g.connect(slider, "Value", circle, "Radius");
    g.connect(circle, "Result", extrude, "Curve");
    g.connect(dist, "Value", extrude, "Distance");
    return g;
}

double maxX(const dn::Document& doc)
{
    ON_BoundingBox box;
    for (const dn::Object& o : doc.objects())
        if (o.geometry) box.Union(o.geometry->BoundingBox());
    return box.IsValid() ? box.m_max.x : NAN;
}

bool pythonThere()
{
    if (!pythonExecutable().empty()) return true;
    std::printf("  (no python3 here: the script node checks are left out)\n");
    return false;
}

struct Run {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    Run() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    const Data& out(NodeId id, size_t o = 0)
    {
        static const Data none;
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o] : none;
    }
};

}  // namespace

TEST(node_player_1_file_with_typed_answers)
{
    ensureRegistryNodes();
    const fs::path dir = scratch("file");
    const std::string path = (dir / "cylinder.dnnodes").string();
    {
        std::ofstream f(path);
        f << writeGraph(cylinderGraph());
    }
    dn::Document doc;
    dn::CommandRunner run{doc};
    // The slider is asked for by default (named after the input it feeds), the number is not.
    run.start("NodePlayer", "\"" + path + "\"");
    CHECK(run.active() && run.prompt().text.find("Radius") != std::string::npos);
    CHECK(run.prompt().text.find("<5>") != std::string::npos);
    run.typed("20");  // past Max: asked again
    CHECK(run.active() && run.prompt().text.find("Radius") != std::string::npos);
    run.typed("8");
    CHECK(!run.active());
    CHECK(doc.objects().size() == 1);  // the end of the graph: the extrusion, not the circle
    CHECK(std::abs(maxX(doc) - 8) < 1e-6);
    CHECK(doc.selected().size() == 1);
    // One undo step.
    CHECK(doc.undo() && doc.objects().empty());
    // Enter keeps the value the file has.
    run.start("NodePlayer", path);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 1 && std::abs(maxX(doc) - 5) < 1e-6);
}

TEST(node_player_2_document_graph_and_asks)
{
    ensureRegistryNodes();
    dn::Document doc;
    Graph g = cylinderGraph();
    // Ask for the number too (named "Height"), and add only the circle.
    NodeId number = 0, circle = 0;
    for (const Node& n : g.nodes()) {
        if (n.kind == "number") number = n.id;
        if (n.kind == "cmd:curve.circle") circle = n.id;
    }
    g.setProp(number, "player.ask", "1");
    g.setProp(number, "name", "Height");
    g.setProp(circle, "player.bake", "1");
    CHECK(playerInputs(g).size() == 2 && playerInputs(g)[1] == number);  // reading order: the slider first
    CHECK(playerOutputs(g) == std::vector<NodeId>{circle});
    doc.setNodeGraph(writeGraph(g));
    dn::CommandRunner run{doc};
    run.start("NodePlayer");
    CHECK(run.active());
    run.input(dn::Input::enter());  // this model's graph
    CHECK(run.prompt().text.find("Radius") != std::string::npos);
    run.typed("3");
    CHECK(run.prompt().text.find("Height") != std::string::npos);
    run.typed("abc");  // not a number: asked again
    CHECK(run.active() && run.prompt().text.find("Height") != std::string::npos);
    run.typed("4");
    CHECK(!run.active() && doc.objects().size() == 1);
    CHECK(std::abs(maxX(doc) - 3) < 1e-6);
    // The ask flag and name are kept in the file.
    Graph back;
    CHECK(readGraph(writeGraph(g), back));
    CHECK(back.node(number) && back.node(number)->prop("name") == "Height" && playerAsks(*back.node(number)));
}

TEST(node_player_3_pick_from_model)
{
    ensureRegistryNodes();
    dn::Document doc;
    dn::CommandRunner make{doc};
    make.start("Circle");
    make.typed("0,0,0");
    make.typed("2");
    CHECK(doc.objects().size() == 1);
    const dn::ObjectId curve = doc.objects()[0].id;
    Graph g;
    const NodeId pick = g.add("model.pick", 0, 0), extrude = g.add("cmd:surface.extrude_crv", 200, 0), h = g.add("number", 0, 100);
    g.setValue(h, "Value", N(3));
    g.connect(pick, "Geometry", extrude, "Curve");
    g.connect(h, "Value", extrude, "Distance");
    doc.setNodeGraph(writeGraph(g));
    dn::CommandRunner run{doc};
    run.start("NodePlayer", "Document");
    CHECK(run.active() && run.prompt().selectObjects);
    run.input(dn::Input::enter());  // nothing selected: asked again
    CHECK(run.active() && run.prompt().selectObjects);
    doc.select(curve);
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2);  // the curve and the extrusion (the picked curve is not added again)
    ON_BoundingBox box;
    for (const dn::Object& o : doc.objects())
        if (o.id != curve) box = o.geometry->BoundingBox();
    CHECK(std::abs(box.m_max.z - 3) < 1e-6);
}

TEST(node_player_4_script_node)
{
    if (!pythonThere()) return;
    Run r;
    const NodeId a = r.g.add("number"), b = r.g.add("number"), s = r.g.add(kScriptKind);
    CHECK(s);
    r.g.setValue(a, "Value", N(2));
    r.g.setValue(b, "Value", N(3.5));
    CHECK(r.g.connect(a, "Value", s, "x") && r.g.connect(b, "Value", s, "y"));
    r.run();
    CHECK(r.g.state(s)->error.empty());
    CHECK(r.out(s).size() == 1 && r.out(s)[0].asNumber() && *r.out(s)[0].asNumber() == 5.5);
    // Ports of its own: a point out, a printed line in Log, links of ports still there kept.
    ScriptSpec spec = scriptSpecOf(*r.g.node(s));
    spec.outputs = {{"p", Type::Point, false}, {"n", Type::Integer, false}};
    spec.code = "p = (x, y, 1)\nn = [1, 2, 3]\nprint('made', p)\n";
    GraphUndo undo;
    undo.record(r.g, "Script");
    std::string why;
    CHECK(setScriptSpec(r.g, s, spec, &why));
    CHECK(r.g.node(s)->kind.rfind("script:", 0) == 0 && r.g.links().size() == 2);
    r.run();
    const NodeKind* k = r.g.kindOf(s);
    CHECK(k && k->outputs.size() == 3 && k->outputs[2].name == kScriptLog);
    CHECK(r.out(s, 0).size() == 1 && r.out(s, 0)[0].asPoint() && r.out(s, 0)[0].asPoint()->DistanceTo(ON_3dPoint(2, 3.5, 1)) < 1e-12);
    CHECK(r.out(s, 1).size() == 3 && r.out(s, 1)[2].asInteger() && *r.out(s, 1)[2].asInteger() == 3);
    CHECK(r.out(s, 2).size() == 1 && r.out(s, 2)[0].asText() && r.out(s, 2)[0].asText()->find("made") == 0);
    // Saved and read back: the kind comes back from the node's own settings.
    Graph back;
    CHECK(readGraph(writeGraph(r.g), back));
    CHECK(back.kindOf(s) && back.kindOf(s)->outputs.size() == 3 && scriptSpecOf(*back.node(s)).code == spec.code);
    // An error, with its line.
    spec.code = "p = (x, y, 1)\nn = 1 / 0\n";
    CHECK(setScriptSpec(r.g, s, spec));
    r.run();
    CHECK(r.g.state(s)->error.find("line 2") != std::string::npos && r.g.state(s)->error.find("ZeroDivisionError") != std::string::npos);
    // Names that are not Python names are refused.
    spec.inputs.push_back({"2x", Type::Number, false});
    CHECK(!setScriptSpec(r.g, s, spec, &why) && !why.empty());
    // Undo brings the starting ports back.
    CHECK(undo.undo(r.g) && r.g.node(s)->kind == kScriptKind);
    // A whole-list input comes in as a Python list.
    ScriptSpec sum = defaultScript();
    sum.inputs = {{"xs", Type::Number, true}};
    sum.outputs = {{"total", Type::Number, false}};
    sum.code = "total = sum(xs)\n";
    const NodeId range = r.g.add("list.range"), s2 = r.g.add(kScriptKind);
    r.g.setValue(range, "End", N(10));  // 0, 2.5, 5, 7.5, 10
    CHECK(setScriptSpec(r.g, s2, sum) && r.g.connect(range, "Range", s2, "xs"));
    r.run();
    CHECK(r.out(s2).size() == 1 && r.out(s2)[0].asNumber() && *r.out(s2)[0].asNumber() == 25 && r.g.state(s2)->runs == 1);
}

TEST(node_player_5_node_packs)
{
    if (!pythonThere()) return;
    const fs::path dir = scratch("packs");
    ScriptSpec add;
    add.name = "Add Two";
    add.description = "a plus b";
    add.inputs = {{"a", Type::Number, false}, {"b", Type::Number, false}};
    add.outputs = {{"c", Type::Number, false}};
    add.code = "c = a + b\n";
    std::string why;
    CHECK(!saveKindFile(dir.string(), add, &why).empty());
    ScriptSpec twice = add;
    twice.name = "Twice";
    twice.inputs = {{"a", Type::Number, false}};
    twice.code = "c = 2 * a\n";
    CHECK(!saveKindFile((dir / "Extra").string(), twice, &why).empty());
    {
        std::ofstream bad(dir / "Extra" / "Broken.dnnode");
        bad << "{ not json";
    }
    std::vector<NodePack> packs = loadNodePacks(dir.string(), {});
    CHECK(packs.size() == 2 && packs[0].name == kMyNodesPack && packs[1].name == "Extra");
    CHECK(packs[0].kinds == std::vector<std::string>{"user:My Nodes/Add_Two"});
    CHECK(packs[1].kinds.size() == 1 && packs[1].problems.size() == 1);
    const NodeKind* k = findKind("user:My Nodes/Add_Two");
    CHECK(k && k->category == "User" && k->group == kMyNodesPack && k->inputs.size() == 2);
    Run r;
    const NodeId n = r.g.add("user:My Nodes/Add_Two"), t = r.g.add("user:Extra/Twice");
    r.g.setValue(n, "a", N(4));
    r.g.setValue(n, "b", N(5));
    r.g.connect(n, "c", t, "a");
    r.run();
    CHECK(r.out(n).size() == 1 && *r.out(n)[0].asNumber() == 9);
    CHECK(r.out(t).size() == 1 && *r.out(t)[0].asNumber() == 18);
    // A pack turned off: its kinds are hidden and fail when run.
    packs = loadNodePacks(dir.string(), {"Extra"});
    CHECK(!packs[1].enabled && kindHidden("user:Extra/Twice") && !kindHidden("user:My Nodes/Add_Two"));
    r.g.markAllDirty();
    r.run();
    CHECK(!r.g.state(t)->error.empty());
    // Read back from its file.
    ScriptSpec back;
    std::ifstream f(dir / "Add_Two.dnnode");
    std::stringstream s;
    s << f.rdbuf();
    CHECK(readKindFile(s.str(), back) && back.name == "Add Two" && back.inputs == add.inputs && back.code == add.code);
    loadNodePacks(dir.string(), {});
    std::error_code ec;
    fs::remove_all(dir, ec);
}
