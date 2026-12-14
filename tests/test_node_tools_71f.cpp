// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 71F (docs/commands/batch71_blender_unreal.md, "71F 节点图变成一个工具"): a node graph saved as a tool is a command
// (core/NodeTools.h). A graph with a geometry input (Pick from Model), a number, a toggle and a choice (a Value List) is
// saved as the tool StackedBox and run as a command: typed with its options, at its prompts, through a macro (and as 71D
// records it): the result equals the graph's own result. describe_command's structure lists its inputs; 71C's adjust
// changes a number and a choice and the result follows; Live=Yes follows the input object when it moves; the tool comes
// back from the settings folder (a restart) and from an exported file; each run is one undo step. All files go to a
// scratch folder (never the user's settings).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>
#include <filesystem>
#include <string>
#include <vector>

#include "core/ActionLog.h"
#include "core/AdjustLast.h"
#include "core/Assets.h"
#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/NodeTools.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace nt = dn::nodetools;
namespace dnn = dn::nodes;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> boxB(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// The node ids of the test graph.
struct Ids {
    dnn::NodeId pick = 0, height = 0, flip = 0, size = 0, expr = 0, vec = 0, scale = 0, move = 0;
};

// Pick (Shape) -> Scale by Size (Small 1, Large 3) about the origin -> Move up by Height (down when Flip).
std::string testGraph(Ids* out = nullptr)
{
    dnn::Graph g;
    Ids i;
    i.pick = g.add("model.pick", 0, 0);
    i.height = g.add("number", 0, 80);
    i.flip = g.add("boolean", 0, 160);
    i.size = g.add("input.valuelist", 0, 240);
    i.expr = g.add("expression", 300, 100);
    i.vec = g.add("vector", 600, 100);
    i.scale = g.add("xf.scale", 300, 0);
    i.move = g.add("xf.move", 900, 0);
    g.setProp(i.pick, "name", "Shape");
    g.setProp(i.height, "name", "Height");
    g.setValue(i.height, "Value", {dnn::Value::number(5)});
    g.setProp(i.flip, "name", "Flip");
    g.setProp(i.size, "name", "Size");
    g.setProp(i.size, "valuelist.items", "Small=1\nLarge=3");
    g.setProp(i.size, "valuelist.selected", "0");
    g.setValue(i.expr, "Expression", {dnn::Value::text("x*(1-2*a)")});
    g.connect(i.height, "Value", i.expr, "x");
    g.connect(i.flip, "Value", i.expr, "a");
    g.setValue(i.vec, "Z", {dnn::Value::number(0)});
    g.connect(i.expr, "Result", i.vec, "Z");
    g.connect(i.pick, "Geometry", i.scale, "Geometry");
    g.connect(i.size, "Value", i.scale, "Factor");
    g.connect(i.scale, "Geometry", i.move, "Geometry");
    g.connect(i.vec, "Vector", i.move, "Motion");
    for (dnn::NodeId n : {i.pick, i.height, i.flip, i.size, i.expr, i.vec, i.scale}) g.setPreview(n, false);
    if (out) *out = i;
    return dnn::writeGraph(g);
}

// The graph's own result for an object and these values (as the editor computes it).
ON_BoundingBox graphResult(const dn::Document& doc, dn::ObjectId obj, double height, bool flip, int size, int* count = nullptr)
{
    Ids i;
    dnn::Graph g;
    dnn::readGraph(testGraph(&i), g);
    g.setRefs(i.pick, {dnn::objectUuidText(*doc.find(obj))});
    g.setValue(i.height, "Value", {dnn::Value::number(height)});
    g.setValue(i.flip, "Value", {dnn::Value::boolean(flip)});
    g.setProp(i.size, "valuelist.selected", std::to_string(size));
    dnn::EvalContext ec;
    ec.model = &doc;
    dnn::Evaluator ev(g);
    ev.runAll(ec);
    ON_BoundingBox b;
    const auto geo = g.geometryOf(i.move);
    for (const auto& x : geo) b.Union(x->BoundingBox());
    if (count) *count = int(geo.size());
    return b;
}

bool sameBox(const ON_BoundingBox& a, const ON_BoundingBox& b)
{
    return a.IsValid() && b.IsValid() && a.m_min.DistanceTo(b.m_min) < 1e-9 && a.m_max.DistanceTo(b.m_max) < 1e-9;
}

ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    return o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox();
}

std::string scratchFolder()
{
    char tmpl[] = "/tmp/dn71f-test-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dn71f-test");
}

// A fresh folder of tools with StackedBox saved into it.
const nt::NodeTool& saveStackedBox(const std::string& folder)
{
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    nt::MakeRequest r;
    r.graph = testGraph();
    r.command = "StackedBox";
    r.name = "Stacked box";
    r.nameZh = "叠起的盒子";
    r.description = "Scales the objects and lifts them.";
    std::string why;
    const auto t = nt::makeTool(r, &why);
    CHECK(t.has_value());
    if (!t) std::printf("    makeTool: %s\n", why.c_str());
    CHECK(nt::saveTool(*t, &why));
    return *nt::findTool("StackedBox");
}

struct S {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::AdjustLast adj{doc, run};
    std::string said;
    dn::ObjectId box = 0;
    S()
    {
        dn::nodetools::forgetLastValues();  // card 77K: each case from the tool's defaults
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
        dn::nodetools::forgetValues();  // card 77J: options remember the last run's values; each case starts from the defaults
    }
    // The objects other than the box.
    std::vector<dn::ObjectId> made() const
    {
        std::vector<dn::ObjectId> v;
        for (const dn::Object& o : doc.objects())
            if (o.id != box) v.push_back(o.id);
        return v;
    }
    ON_BoundingBox madeBox() const
    {
        ON_BoundingBox b;
        for (dn::ObjectId id : made()) b.Union(boxOf(doc, id));
        return b;
    }
};

}  // namespace

TEST(node_tools_71f_1_inputs_and_record)
{
    Ids ids;
    dnn::Graph g;
    CHECK(dnn::readGraph(testGraph(&ids), g));
    const auto c = nt::candidateInputs(g);
    CHECK(c.size() == 4);
    if (c.size() == 4) {
        CHECK(c[0].kind == nt::ToolInput::Kind::Geometry && c[0].name == "Shape" && c[0].node == ids.pick);
        CHECK(c[1].kind == nt::ToolInput::Kind::Number && c[1].name == "Height" && c[1].def == "5");
        CHECK(c[2].kind == nt::ToolInput::Kind::Toggle && c[2].name == "Flip" && c[2].def == "No");
        CHECK(c[3].kind == nt::ToolInput::Kind::Choice && c[3].name == "Size" && c[3].def == "Small");
        CHECK(c[3].choices == std::vector<std::string>({"Small", "Large"}));
    }
    // Names that cannot be commands.
    CHECK(!nt::checkCommandName("Box").empty());
    CHECK(!nt::checkCommandName("1Box").empty());
    CHECK(!nt::checkCommandName("Stacked Box").empty());
    CHECK(!nt::checkCommandName("Live").empty());
    CHECK(!nt::checkCommandName("Taken", [](const std::string& n) { return n == "Taken"; }).empty());
    CHECK(nt::checkCommandName("StackedBox").empty());
    // A graph with nothing to add is refused.
    {
        dnn::Graph empty;
        const dnn::NodeId n = empty.add("number", 0, 0);
        empty.setPreview(n, false);
        nt::MakeRequest r;
        r.graph = dnn::writeGraph(empty);
        r.command = "NothingTool";
        std::string why;
        CHECK(!nt::makeTool(r, &why) && why.find("nothing to add") != std::string::npos);
    }
    // Only some inputs, with an own name.
    {
        nt::MakeRequest r;
        r.graph = testGraph();
        r.command = "Lift";
        r.inputs = {ids.pick, ids.height};
        r.names[ids.height] = "rise by";
        const auto t = nt::makeTool(r);
        CHECK(t && t->inputs.size() == 2 && t->option("RiseBy") && !t->option("Flip"));
    }
    // The record: written and read back the same; as an asset.
    nt::MakeRequest r;
    r.graph = testGraph();
    r.command = "StackedBox";
    r.nameZh = "叠起的盒子";
    r.menu = "menu.tools";
    r.icon = "solid.box";
    r.live = true;
    const auto t = nt::makeTool(r);
    CHECK(t.has_value());
    nt::NodeTool back;
    std::string why;
    CHECK(nt::readTool(nt::toolJson(*t), back, &why));
    CHECK(back.command == "StackedBox" && back.nameZh == "叠起的盒子" && back.menu == "menu.tools" && back.icon == "solid.box" && back.live);
    CHECK(back.inputs.size() == 4 && back.inputs[3].choices == t->inputs[3].choices && back.inputs[3].values == t->inputs[3].values);
    const dn::assets::Asset a = nt::toolAsset(*t);
    dn::assets::Asset a2;
    CHECK(dn::assets::readAsset(dn::assets::writeAsset(a), a2, &why));
    CHECK(a2.kind == "node_tool" && a2.id == "tool-stackedbox" && nt::toolOfAsset(a2).has_value());
    CHECK(dn::assets::kind("node_tool") != nullptr);
    // A thumbnail is drawn (its graph).
    CHECK(dn::assets::drawThumbnail(a2, nullptr, 64).opaquePixels() > 100);
    // Values read as typed.
    CHECK(nt::readValue(t->inputs[1], "7.5") == std::optional<std::string>("7.5"));
    CHECK(!nt::readValue(t->inputs[1], "tall"));
    CHECK(nt::readValue(t->inputs[2], "yes") == std::optional<std::string>("Yes"));
    CHECK(nt::readValue(t->inputs[3], "large") == std::optional<std::string>("Large"));
    CHECK(!nt::readValue(t->inputs[3], "Huge", &why) && why.find("Small, Large") != std::string::npos);
}

TEST(node_tools_71f_2_run_typed_equals_graph)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    CHECK(dn::createCommand("StackedBox") != nullptr);
    CHECK(dn::isRuntimeCommand("stackedbox") && !dn::isRuntimeCommand("Box"));
    const auto names = dn::implementedCommands();
    CHECK(std::find(names.begin(), names.end(), "StackedBox") != names.end());

    // Typed with its options, on the objects selected first: runs at once.
    {
        S s;
        s.doc.select(s.box);
        const size_t undo = s.doc.undoCount();
        s.run.holdOptions({{"Height", "8"}, {"Flip", "Yes"}, {"Size", "Large"}});
        s.run.start("StackedBox");
        CHECK(!s.run.active());
        CHECK(s.made().size() == 1);
        int n = 0;
        const ON_BoundingBox want = graphResult(s.doc, s.box, 8, true, 1, &n);
        CHECK(n == 1);
        CHECK(sameBox(s.madeBox(), want));
        CHECK(std::abs(want.m_min.z + 8) < 1e-9 && std::abs(want.m_max.x - 30) < 1e-9);
        // One undo step.
        CHECK(s.doc.undoCount() == undo + 1 && s.doc.undoName() == "StackedBox");
        CHECK(s.doc.undo());
        CHECK(s.made().empty() && s.doc.objects().size() == 1);
    }
    // At its prompts: options by name (a number asked for, a toggle flipped, a choice picked), the objects selected
    // at the prompt, Enter.
    {
        S s;
        s.run.typed("StackedBox");
        CHECK(s.run.active() && s.run.prompt().selectObjects);
        CHECK(s.run.promptLine().find("Height=5") != std::string::npos && s.run.promptLine().find("Size=Small") != std::string::npos);
        s.run.typed("Height");
        s.run.typed("3");
        s.run.typed("Flip");
        s.run.typed("Size");
        s.run.typed("Large");
        CHECK(s.run.promptLine().find("Height=3") != std::string::npos && s.run.promptLine().find("Flip=Yes") != std::string::npos &&
              s.run.promptLine().find("Size=Large") != std::string::npos);
        s.run.typed("");  // nothing selected: asks again
        CHECK(s.run.active());
        s.doc.select(s.box);
        s.run.typed("");
        CHECK(!s.run.active());
        CHECK(sameBox(s.madeBox(), graphResult(s.doc, s.box, 3, true, 1)));
        // Card 77K: the next run starts from these values (remembered between runs), not the defaults.
        s.doc.clearSelection();
        s.run.typed("StackedBox");
        CHECK(s.run.promptLine().find("Height=3") != std::string::npos && s.run.promptLine().find("Flip=Yes") != std::string::npos &&
              s.run.promptLine().find("Size=Large") != std::string::npos);
        s.run.input(dn::Input::escape());
        dn::nodetools::forgetLastValues();
        // Name=Value at the prompt, a value refused.
        s.doc.clearSelection();
        s.run.typed("StackedBox");
        s.run.typed("Size=Huge");
        CHECK(s.said.find("Small, Large") != std::string::npos);
        s.run.typed("Height=2");
        s.doc.select(s.box);
        s.run.typed("");
        CHECK(!s.run.active());
    }
    // The menu's way: options after the name.
    {
        S s;
        s.doc.select(s.box);
        s.run.start("StackedBox", "Height=4 Size=Large");
        CHECK(!s.run.active() && sameBox(s.madeBox(), graphResult(s.doc, s.box, 4, false, 1)));
    }
    fs::remove_all(folder);
}

TEST(node_tools_71f_3_macro_and_recorded_actions)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    // A macro (ReadCommandFile's player): the selection, then the tool with its options.
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        dn::CommandFilePlayer player{run};
        std::string said;
        run.onFinished([&](const std::string&) { player.commandEnded(true); });
        run.onCancelled([&](const std::string&) { player.commandEnded(false); });
        run.onMessage([&](const std::string& m) { said += m + "\n"; });
        player.onMessage([&](const std::string& m) { said += m + "\n"; });
        const dn::ObjectId box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
        player.play(dn::commandFileLines("SelID #" + std::to_string(box) + "\nStackedBox Height=6 Flip=No Size=Large\n"), "tool.txt");
        CHECK(!player.playing() && player.stoppedAt() == -1);
        CHECK(doc.objects().size() == 2);
        ON_BoundingBox got;
        for (const dn::Object& o : doc.objects())
            if (o.id != box) got.Union(o.geometry->BoundingBox());
        CHECK(sameBox(got, graphResult(doc, box, 6, false, 1)));
        if (doc.objects().size() != 2) std::printf("%s\n", said.c_str());
    }
    // 71D: run by hand at its prompts, recorded as command lines; the lines played on a fresh document give the same.
    {
        dn::Document doc;
        dn::CommandRunner run{doc};
        dn::ActionRecorder rec{doc};
        run.setActionTap({[&](const std::string& n, const std::string& a, const std::vector<std::pair<std::string, std::string>>& h) {
                              rec.commandStarted(n, a, h);
                          },
                          [&](const dn::Input& in, const dn::Prompt& p) { rec.commandInput(in, p); },
                          [&](const std::string& n, bool f) { rec.commandEnded(n, f); }});
        const dn::ObjectId box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
        run.typed("StackedBox");
        run.typed("Height=7");
        run.typed("Size");
        run.typed("Large");
        doc.select(box);
        run.typed("");
        CHECK(!run.active() && doc.objects().size() == 2);
        std::string text;
        for (const dn::ActionLine& l : rec.lines()) text += l.text + "\n";
        CHECK(text.find("StackedBox") != std::string::npos);
        dn::Document doc2;
        dn::CommandRunner run2{doc2};
        dn::CommandFilePlayer player{run2};
        run2.onFinished([&](const std::string&) { player.commandEnded(true); });
        run2.onCancelled([&](const std::string&) { player.commandEnded(false); });
        const dn::ObjectId box2 = doc2.add(*boxB(0, 0, 0, 10, 10, 10));
        CHECK(box2 == box);
        player.play(dn::commandFileLines(text), "actions.txt");
        CHECK(!player.playing() && player.stoppedAt() == -1);
        CHECK(doc2.objects().size() == 2);
        ON_BoundingBox a, b;
        for (const dn::Object& o : doc.objects())
            if (o.id != box) a.Union(o.geometry->BoundingBox());
        for (const dn::Object& o : doc2.objects())
            if (o.id != box2) b.Union(o.geometry->BoundingBox());
        CHECK(sameBox(a, b) && sameBox(a, graphResult(doc, box, 7, false, 1)));
        if (!sameBox(a, b)) std::printf("    recorded:\n%s\n", text.c_str());
    }
    fs::remove_all(folder);
}

TEST(node_tools_71f_4_describe_lists_inputs)
{
    const std::string folder = scratchFolder();
    const nt::NodeTool& t = saveStackedBox(folder);
    const std::string js = dn::commandSchemaJson(nt::schemaOf(t), 1);
    for (const char* w : {"\"StackedBox\"", "Select objects for Shape", "\"Height\"", "\"Flip\"", "\"Size\"", "\"Small\"", "\"Large\"", "\"Live\"",
                          "selection or asks", "\"toggle\"", "\"choice\"", "\"number\""})
        CHECK(js.find(w) != std::string::npos);
    const dn::CommandGuide g = nt::guideOf(t);
    CHECK(g.example == "StackedBox Height=5 Flip=No Size=Small");
    CHECK(g.selectFirst && g.options.size() == 4);
    const std::string gj = dn::commandGuideJson(g);
    CHECK(gj.find("Height") != std::string::npos && gj.find("Large") != std::string::npos);
    CHECK(nt::describe(t).find("choice Size = Small (Small|Large)") != std::string::npos);
    fs::remove_all(folder);
}

TEST(node_tools_71f_5_adjust_last)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    CHECK(dn::rerunRule("StackedBox").ok);
    // Run at once on the objects selected first (no prompt showed the options): its values still adjust.
    {
        S s;
        s.doc.select(s.box);
        const size_t undo = s.doc.undoCount();
        s.run.start("StackedBox");
        CHECK(s.adj.current() != nullptr);
        const auto vals = s.adj.values();
        std::string keys;
        for (const auto& v : vals) keys += v.key + "=" + v.value + " ";
        CHECK(keys.find("Height=5") != std::string::npos && keys.find("Flip=No") != std::string::npos &&
              keys.find("Size=Small") != std::string::npos && keys.find("Live=No") != std::string::npos);
        for (const auto& v : vals)
            if (v.key == "Size") CHECK(v.choices == std::vector<std::string>({"Small", "Large"}) && !v.number && !v.yesNo);
        auto r = s.adj.adjust({{"Height", "12"}});
        CHECK(r.ok);
        if (!r.ok) std::printf("    adjust: %s\n", r.why.c_str());
        CHECK(sameBox(s.madeBox(), graphResult(s.doc, s.box, 12, false, 0)));
        CHECK(s.doc.undoCount() == undo + 1);
        r = s.adj.adjust({{"Size", "large"}});
        CHECK(r.ok && sameBox(s.madeBox(), graphResult(s.doc, s.box, 12, false, 1)));
        r = s.adj.adjust({{"Size", "Huge"}});
        CHECK(!r.ok && r.why.find("Small, Large") != std::string::npos);
        CHECK(s.made().size() == 1 && s.doc.undoCount() == undo + 1);
        CHECK(s.doc.undo() && s.made().empty());
    }
    // Run at its prompts: adjusted the same way.
    {
        S s;
        s.run.typed("StackedBox");
        s.doc.select(s.box);
        s.run.typed("");
        auto r = s.adj.adjust({{"Height", "1"}, {"Flip", "Yes"}});
        CHECK(r.ok && sameBox(s.madeBox(), graphResult(s.doc, s.box, 1, true, 0)));
        CHECK(s.made().size() == 1);
    }
    fs::remove_all(folder);
}

TEST(node_tools_71f_6_live_follows_the_input)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    S s;
    s.doc.select(s.box);
    s.run.start("StackedBox", "Live=Yes Size=Large");
    CHECK(s.made().size() == 1);
    const dn::ObjectId child = s.made().empty() ? 0 : s.made().front();
    CHECK(s.doc.find(child) && dn::historyOf(*s.doc.find(child)));
    const ON_BoundingBox before = boxOf(s.doc, child);
    // The box moved 100 along X: the result follows (scaled 3 about the origin: 300 along X), keeping its id.
    {
        ON_Xform m = ON_Xform::TranslationTransformation(100, 0, 0);
        std::unique_ptr<ON_Geometry> g(s.doc.find(s.box)->geometry->Duplicate());
        g->Transform(m);
        s.doc.beginUndo("Move");
        s.doc.replace(s.box, *g);
        s.doc.endUndo();
    }
    const ON_BoundingBox after = boxOf(s.doc, child);
    CHECK(std::abs(after.m_min.x - before.m_min.x - 300) < 1e-9 && std::abs(after.m_max.x - before.m_max.x - 300) < 1e-9);
    CHECK(sameBox(after, graphResult(s.doc, s.box, 5, false, 1)));
    // Through the Move command too.
    s.doc.clearSelection();
    s.doc.select(s.box);
    s.run.start("Move");
    s.run.typed("0,0,0");
    s.run.typed("0,50,0");
    CHECK(std::abs(boxOf(s.doc, child).m_min.y - after.m_min.y - 150) < 1e-9);
    // Adjusting a live run goes through its history (the same child), and stays live.
    s.doc.clearSelection();
    s.doc.select(s.box);
    s.run.start("StackedBox", "Live=Yes");
    const auto list = s.made();
    const dn::ObjectId child2 = list.back();
    const auto r = s.adj.adjust({{"Height", "20"}});
    CHECK(r.ok);
    // Card 77J: the second run remembers Size=Large from the first.
    CHECK(sameBox(boxOf(s.doc, r.made.empty() ? child2 : r.made.front()), graphResult(s.doc, s.box, 20, false, 1)));
    fs::remove_all(folder);
}

TEST(node_tools_71f_7_restart_export_import)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    CHECK(fs::exists(fs::path(folder) / "tool-stackedbox.json"));
    // It is an asset of the library's user folder.
    {
        const dn::assets::Library lib = dn::assets::load(folder, nullptr);
        const dn::assets::Asset* a = lib.find("user:tool-stackedbox");
        CHECK(a && a->kind == "node_tool" && a->nameZh == "叠起的盒子");
        CHECK(!dn::assets::search(lib, "叠起的盒子").empty());
        dn::Document doc;
        if (a) {
            const auto placed = dn::assets::place(doc, *a, dn::assets::spotBelow(doc, P(0, 0, 0)));
            CHECK(placed.ok && placed.command == "StackedBox");
        }
    }
    // A restart: the commands made at run time are gone, then read back from the settings folder.
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    CHECK(!dn::createCommand("StackedBox"));
    std::vector<std::string> problems;
    CHECK(nt::loadFolder(&problems) == 1 && problems.empty());
    {
        S s;
        s.doc.select(s.box);
        s.run.start("StackedBox", "Height=9");
        CHECK(sameBox(s.madeBox(), graphResult(s.doc, s.box, 9, false, 0)));
    }
    // Exported to a file, deleted, imported again.
    const std::string file = folder + "/give.sftool";
    std::string why;
    CHECK(nt::exportTool("StackedBox", file, &why));
    CHECK(nt::deleteTool("StackedBox", &why));
    CHECK(!nt::findTool("StackedBox") && !fs::exists(fs::path(folder) / "tool-stackedbox.json"));
    const auto imported = nt::importTool(file, &why);
    CHECK(imported && imported->command == "StackedBox" && nt::findTool("StackedBox"));
    CHECK(fs::exists(fs::path(folder) / "tool-stackedbox.json"));
    {
        S s;
        s.doc.select(s.box);
        s.run.start("StackedBox", "Flip=Yes");
        CHECK(sameBox(s.madeBox(), graphResult(s.doc, s.box, 5, true, 0)));
    }
    // A file that is not a tool is refused.
    {
        const std::string bad = folder + "/bad.sftool";
        FILE* f = std::fopen(bad.c_str(), "w");
        std::fputs("{\"format\": \"something\"}", f);
        std::fclose(f);
        CHECK(!nt::importTool(bad, &why));
    }
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    fs::remove_all(folder);
}

TEST(node_tools_71f_8_commands_for_tools)
{
    const std::string folder = scratchFolder();
    saveStackedBox(folder);
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const std::string file = folder + "/out.sftool";
    run.typed("ExportNodeTool");
    run.typed("StackedBox");
    run.typed(file);
    CHECK(!run.active() && fs::exists(file));
    run.typed("DeleteNodeTool");
    run.typed("StackedBox");
    CHECK(!run.active() && !nt::findTool("StackedBox"));
    run.typed("ImportNodeTool");
    run.typed(file);
    CHECK(!run.active() && nt::findTool("StackedBox"));
    run.start("NodeTools");
    CHECK(said.find("StackedBox") != std::string::npos);
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    fs::remove_all(folder);
}
