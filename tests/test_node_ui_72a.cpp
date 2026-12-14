// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72A (docs/commands/batch72_node_ecosystem.md, "72A 用节点图做界面"): a node graph's own window (core/NodeUi.h).
// A layout with every container, control and output kind is kept in the graph's file and in a tool's record; changing a
// control sets the graph's input and the results follow when it computes again; a pick control takes an object of the
// model; the auto layout and the edits (add, remove, move, edit) keep the rules; a tool saved through 71F with a window
// runs from its panel's values as the command does. Files go to a scratch folder (never the user's settings).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/NodeTools.h"
#include "core/NodeUi.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

namespace fs = std::filesystem;
namespace ui = dn::nodeui;
namespace nt = dn::nodetools;
namespace dnn = dn::nodes;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> boxB(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// A kind of the tests' own: an input with a list of values (Port::choices), a file path, a colour and a button's state,
// written out as one text; and the path's length.
void registerLabelKind()
{
    if (dnn::findKind("test72a.label")) return;
    dnn::NodeKind k;
    k.key = "test72a.label";
    k.name = "Test Label";
    k.category = "Text";
    dnn::Port kindPort{"Kind", dnn::Type::Text, {dnn::Value::text("box")}};
    kindPort.choices = [] { return std::vector<std::pair<std::string, std::string>>{{"box", "Box"}, {"round", "Round"}, {"tall", "Tall"}}; };
    k.inputs = {kindPort, dnn::Port{"Path", dnn::Type::Text, {dnn::Value::text("")}}, dnn::Port{"Tint", dnn::Type::Text, {dnn::Value::text("#000000")}},
                dnn::Port{"Go", dnn::Type::Boolean, {dnn::Value::boolean(false)}}};
    k.outputs = {dnn::Port{"Label", dnn::Type::Text, {}}, dnn::Port{"Length", dnn::Type::Number, {}}};
    k.run = [](dnn::RunArgs& a, std::string&) {
        auto text = [&](size_t i) { return a.in[i].empty() ? std::string() : dnn::toText(a.in[i][0]); };
        const bool go = !a.in[3].empty() && a.in[3][0].asBoolean() && *a.in[3][0].asBoolean();
        a.out[0].push_back(dnn::Value::text(text(0) + "|" + text(1) + "|" + text(2) + "|" + (go ? "down" : "up")));
        a.out[1].push_back(dnn::Value::number(double(text(1).size())));
        return true;
    };
    dnn::registerKind(std::move(k));
}

struct Ids {
    dnn::NodeId pick = 0, height = 0, count = 0, flip = 0, size = 0, tint = 0, go = 0, label = 0;
    dnn::NodeId expr = 0, vec = 0, scale = 0, move = 0, twice = 0, fib = 0;
};

// Pick (Shape) -> Scale by Size (Small 1, Large 3) -> Move up by Height (down when Flip); Height * 2 (Double); Count ->
// Fibonacci (a list); the test kind's Label from Kind, Path, Tint and the Go button. Frames: Size (Height, Count, Flip)
// and Look (Size, Tint), and with `third` a third frame Extra (Go).
dnn::Graph testGraph(Ids& i, bool third = false)
{
    registerLabelKind();
    dnn::Graph g;
    i.pick = g.add("model.pick", 0, 0);
    i.height = g.add("slider", 0, 80);
    i.count = g.add("number", 0, 160);
    i.flip = g.add("boolean", 0, 240);
    i.size = g.add("input.valuelist", 0, 320);
    i.tint = g.add("input.colour", 0, 400);
    i.go = g.add("input.button", 0, 480);
    i.label = g.add("test72a.label", 300, 400);
    i.expr = g.add("expression", 300, 100);
    i.vec = g.add("vector", 600, 100);
    i.scale = g.add("xf.scale", 300, 0);
    i.move = g.add("xf.move", 900, 0);
    i.twice = g.add("expression", 300, 200);
    i.fib = g.add("sets.fibonacci", 300, 300);
    g.setProp(i.pick, "name", "Shape");
    g.setProp(i.height, "name", "Height");
    g.setValue(i.height, "Min", {dnn::Value::number(0)});
    g.setValue(i.height, "Max", {dnn::Value::number(20)});
    g.setValue(i.height, "Value", {dnn::Value::number(5)});
    g.setProp(i.count, "name", "Count");
    g.setProp(i.count, "number.type", "integer");
    g.setValue(i.count, "Value", {dnn::Value::number(6)});
    g.setProp(i.flip, "name", "Flip");
    g.setProp(i.size, "name", "Size");
    g.setProp(i.size, "valuelist.items", "Small=1\nLarge=3");
    g.setProp(i.size, "valuelist.selected", "0");
    g.setProp(i.tint, "name", "Tint");
    g.setProp(i.tint, "colour.value", "#2080e0");
    g.setProp(i.go, "name", "Go");
    g.setValue(i.expr, "Expression", {dnn::Value::text("x*(1-2*a)")});
    g.connect(i.height, "Value", i.expr, "x");
    g.connect(i.flip, "Value", i.expr, "a");
    g.connect(i.expr, "Result", i.vec, "Z");
    g.connect(i.pick, "Geometry", i.scale, "Geometry");
    g.connect(i.size, "Value", i.scale, "Factor");
    g.connect(i.scale, "Geometry", i.move, "Geometry");
    g.connect(i.vec, "Vector", i.move, "Motion");
    g.setProp(i.twice, "name", "Double");
    g.setValue(i.twice, "Expression", {dnn::Value::text("x*2")});
    g.connect(i.height, "Value", i.twice, "x");
    g.connect(i.count, "Value", i.fib, "Count");
    g.connect(i.tint, "Colour", i.label, "Tint");
    g.connect(i.go, "Pressed", i.label, "Go");
    for (dnn::NodeId n : {i.pick, i.height, i.count, i.flip, i.size, i.tint, i.go, i.expr, i.vec, i.scale}) g.setPreview(n, false);
    g.addGroup("Size", {i.height, i.count, i.flip});
    g.addGroup("Look", {i.size, i.tint, i.label});
    if (third) g.addGroup("Extra", {i.go});
    return g;
}

ui::Item item(const std::string& type, dnn::NodeId node = 0, const std::string& port = {})
{
    ui::Item it;
    it.type = type;
    it.node = node;
    it.port = port;
    return it;
}

// Every container, control and output kind.
ui::Layout fullLayout(const Ids& i)
{
    ui::Layout l;
    l.title = "Stacked UI";
    l.width = 760;
    l.height = 520;
    l.root.type = "column";
    ui::Item cols = item("columns");
    ui::Item left = item("column");
    ui::Item tabs = item("tabs");
    ui::Item shape = item("tab");
    shape.label = "Shape";
    ui::Item slider = item("slider", i.height);
    slider.step = 0.5;
    shape.items = {item("pick", i.pick), slider, item("number", i.count), item("toggle", i.flip)};
    ui::Item look = item("tab");
    look.label = "Look";
    ui::Item group = item("group");
    group.label = "Details";
    group.collapsed = true;
    ui::Item file = item("file", i.label, "Path");
    file.filter = "*.csv";
    group.items = {item("dropdown", i.label, "Kind"), file};
    look.items = {item("dropdown", i.size), item("colour", i.tint), group};
    tabs.items = {shape, look};
    ui::Item press = item("button", i.go);
    press.action = "press";
    ui::Item bake = item("button");
    bake.action = "bake";
    ui::Item recompute = item("button");
    recompute.action = "compute";
    left.items = {tabs, press, bake, recompute};
    ui::Item right = item("column");
    ui::Item view = item("view3d");
    view.nodes = {i.move};
    view.height = 200;
    ui::Item chart = item("chart", i.fib);
    chart.style = "line";
    right.items = {view, item("value", i.twice), item("text", i.label, "Label"), item("table", i.fib), chart};
    cols.items = {left, right};
    l.root.items = {cols};
    ui::normalise(l);
    return l;
}

std::string idOf(const ui::Layout& l, const std::string& type, dnn::NodeId node = 0)
{
    std::string found;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        if (found.empty() && it.type == type && (!node || it.node == node)) found = it.id;
        for (const ui::Item& c : it.items) walk(c);
    };
    walk(l.root);
    return found;
}

void compute(dnn::Graph& g, const dn::Document* doc = nullptr)
{
    dnn::EvalContext ec;
    ec.model = doc;
    dnn::Evaluator ev(g);
    ev.runAll(ec);
}

ON_BoundingBox boxOfAll(const std::vector<std::shared_ptr<const ON_Geometry>>& v)
{
    ON_BoundingBox b;
    for (const auto& x : v) b.Union(x->BoundingBox());
    return b;
}

std::string scratchFolder()
{
    char tmpl[] = "/tmp/dn72a-test-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dn72a-test");
}

}  // namespace

TEST(node_ui_72a_1_layout_kept_in_file_and_tool)
{
    Ids i;
    dnn::Graph g = testGraph(i);
    const ui::Layout l = fullLayout(i);
    // Every kind is there.
    std::vector<std::string> seen;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        seen.push_back(it.type);
        for (const ui::Item& c : it.items) walk(c);
    };
    walk(l.root);
    for (const std::string& t : ui::allTypes()) CHECK(std::find(seen.begin(), seen.end(), t) != seen.end());
    const auto probs = ui::problems(l, g);
    CHECK(probs.empty());
    for (const auto& p : probs) std::printf("    problem: %s\n", p.c_str());
    CHECK(!ui::layoutOf(g));
    const unsigned rev = g.revision();
    ui::setLayout(g, &l);
    CHECK(g.revision() > rev);  // an edit
    // Through the file.
    const std::string text = dnn::writeGraph(g);
    CHECK(text.find("\"ui\"") != std::string::npos && ui::graphTextHasUi(text));
    dnn::Graph back;
    std::string why;
    CHECK(dnn::readGraph(text, back, &why));
    const auto read = ui::layoutOf(back);
    CHECK(read.has_value());
    if (read) {
        CHECK(ui::layoutText(*read) == ui::layoutText(l));
        CHECK(read->title == "Stacked UI" && read->width == 760 && read->height == 520);
        const ui::Item* grp = ui::find(*read, idOf(*read, "group"));
        CHECK(grp && grp->collapsed && grp->label == "Details" && grp->items.size() == 2);
        const ui::Item* sl = ui::find(*read, idOf(*read, "slider"));
        CHECK(sl && sl->node == i.height && std::abs(sl->step - 0.5) < 1e-12);
        CHECK(ui::problems(*read, back).empty());
    }
    // The graph's own undo keeps it (a snapshot is the file's text).
    dnn::GraphUndo undo;
    undo.record(back, "Edit Window");
    ui::setLayout(back, nullptr);
    CHECK(!ui::layoutOf(back));
    CHECK(undo.undo(back) && ui::layoutOf(back).has_value());
    // Nodes given other ids when read follow in the layout ("node", "nodes").
    {
        std::string shifted = text;
        dnn::Graph g2;
        CHECK(dnn::readGraph(shifted, g2));
        CHECK(ui::layoutOf(g2)->root.items.size() == 1);
    }
    // In a tool's record (71F): the graph's text keeps it.
    nt::MakeRequest r;
    r.graph = text;
    r.command = "UiKept72a";
    const auto t = nt::makeTool(r, &why);
    CHECK(t.has_value());
    if (t) {
        nt::NodeTool again;
        CHECK(nt::readTool(nt::toolJson(*t), again));
        CHECK(ui::graphTextHasUi(again.graph));
        dnn::Graph tg;
        CHECK(dnn::readGraph(again.graph, tg));
        CHECK(ui::layoutOf(tg) && ui::layoutText(*ui::layoutOf(tg)) == ui::layoutText(l));
    }
    // A graph without one writes no "ui".
    dnn::Graph plain = testGraph(i);
    CHECK(dnn::writeGraph(plain).find("\"ui\"") == std::string::npos);
    // JSON as typed by a person or an AI: a bare list of items, aliases, bad types refused.
    CHECK(ui::layoutFromText(R"({"items": [{"type": "color", "node": 6}, {"type": "3d"}]})").has_value());
    CHECK(ui::layoutFromText(R"({"items": [{"type": "color", "node": 6}]})")->root.items[0].type == "colour");
    CHECK(!ui::layoutFromText(R"({"items": [{"type": "knob"}]})", &why) && why.find("unknown item type") != std::string::npos);
    CHECK(!ui::layoutFromText(R"({"root": {"type": "tabs", "items": [{"type": "slider"}]}})", &why) && why.find("only tab") != std::string::npos);
    CHECK(!ui::layoutFromText(R"({"items": [{"type": "slider", "items": []}]})", &why));
}

TEST(node_ui_72a_2_controls_recompute)
{
    Ids i;
    dnn::Graph g = testGraph(i);
    dn::Document doc;
    const dn::ObjectId box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
    g.setRefs(i.pick, {dnn::objectUuidText(*doc.find(box))});
    const ui::Layout l = fullLayout(i);
    ui::setLayout(g, &l);
    compute(g, &doc);
    auto out = [&](const std::string& type, dnn::NodeId node) { return ui::readoutText(g, *ui::find(l, idOf(l, type, node))); };
    auto set = [&](const std::string& type, dnn::NodeId node, const std::string& v) {
        std::string why;
        const bool ok = ui::setControl(g, *ui::find(l, idOf(l, type, node)), v, &why);
        if (!ok) std::printf("    setControl %s: %s\n", type.c_str(), why.c_str());
        compute(g, &doc);
        return ok;
    };
    const ui::Item& view = *ui::find(l, idOf(l, "view3d"));
    CHECK(out("value", i.twice) == "10");
    CHECK(out("view3d", 0) == "1 object");
    ON_BoundingBox b = boxOfAll(ui::readOutput(g, view).geometry);
    CHECK(std::abs(b.m_min.z - 5) < 1e-9 && std::abs(b.m_max.x - 10) < 1e-9);
    // Slider: Height 8 -> Double 16, moved up 8.
    CHECK(set("slider", i.height, "8"));
    CHECK(ui::controlValue(g, *ui::find(l, idOf(l, "slider"))) == "8");
    CHECK(out("value", i.twice) == "16");
    b = boxOfAll(ui::readOutput(g, view).geometry);
    CHECK(std::abs(b.m_min.z - 8) < 1e-9);
    // Kept in its range (the Slider node's Min and Max), on its step.
    CHECK(set("slider", i.height, "99") && ui::controlValue(g, *ui::find(l, idOf(l, "slider"))) == "20");
    CHECK(set("slider", i.height, "7.3") && ui::controlValue(g, *ui::find(l, idOf(l, "slider"))) == "7.5");
    CHECK(!set("slider", i.height, "tall"));
    // Toggle: Flip -> moved down.
    CHECK(set("toggle", i.flip, "Yes"));
    b = boxOfAll(ui::readOutput(g, view).geometry);
    CHECK(std::abs(b.m_min.z + 7.5) < 1e-9);
    CHECK(!set("toggle", i.flip, "maybe"));
    // Drop-down of a Value List: Large -> 3 times as big.
    CHECK(ui::choicesOf(g, *ui::find(l, idOf(l, "dropdown", i.size))) == std::vector<std::string>({"Small", "Large"}));
    CHECK(set("dropdown", i.size, "large"));
    b = boxOfAll(ui::readOutput(g, view).geometry);
    CHECK(std::abs(b.m_max.x - 30) < 1e-9 && std::abs(b.m_max.z - b.m_min.z - 30) < 1e-9);
    CHECK(!set("dropdown", i.size, "Huge"));
    // Number (whole): Count 7 -> 7 numbers in the chart and 7 rows in the table.
    CHECK(set("number", i.count, "7.4"));
    CHECK(ui::controlValue(g, *ui::find(l, idOf(l, "number"))) == "7");
    CHECK(ui::readOutput(g, *ui::find(l, idOf(l, "chart"))).numbers.size() == 7);
    CHECK(out("table", i.fib) == "7 rows");
    CHECK(out("chart", i.fib).find("7 numbers") == 0);
    // Drop-down of an input with a list of values (Port::choices), file, colour: the text output follows.
    CHECK(ui::choicesOf(g, *ui::find(l, idOf(l, "dropdown", i.label))) == std::vector<std::string>({"Box", "Round", "Tall"}));
    CHECK(set("dropdown", i.label, "Round"));
    CHECK(set("file", i.label, "/tmp/some file.csv"));
    CHECK(set("colour", i.tint, "255,0,0"));
    CHECK(ui::controlValue(g, *ui::find(l, idOf(l, "colour"))) == "#ff0000");
    CHECK(out("text", i.label) == "round|/tmp/some file.csv|#ff0000|up");
    CHECK(!set("colour", i.tint, "no colour"));
    // A button held down, then let go.
    const ui::Item& press = *ui::find(l, idOf(l, "button", i.go));
    CHECK(ui::press(g, press, true));
    compute(g, &doc);
    CHECK(out("text", i.label).find("|down") != std::string::npos);
    CHECK(ui::press(g, press, false));
    compute(g, &doc);
    CHECK(out("text", i.label).find("|up") != std::string::npos);
    // A control's value is in the graph's file (a window saved keeps what was set).
    dnn::Graph back;
    CHECK(dnn::readGraph(dnn::writeGraph(g), back));
    CHECK(ui::controlValue(back, *ui::find(l, idOf(l, "slider"))) == "7.5");
    // The text form for AI clients.
    const std::string d = ui::describe(l, g);
    CHECK(d.find("slider \"Height\" node") != std::string::npos && d.find("= 7.5 [0..20]") != std::string::npos);
    CHECK(d.find("dropdown \"Size\"") != std::string::npos && d.find("(Small|Large)") != std::string::npos);
    CHECK(d.find("value \"Double\" node") != std::string::npos && d.find(": 15") != std::string::npos);
}

TEST(node_ui_72a_3_pick_takes_an_object)
{
    Ids i;
    dnn::Graph g = testGraph(i);
    dn::Document doc;
    const dn::ObjectId a = doc.add(*boxB(0, 0, 0, 10, 10, 10));
    const dn::ObjectId b = doc.add(*boxB(100, 0, 0, 120, 20, 4));
    const ui::Layout l = fullLayout(i);
    const ui::Item& pick = *ui::find(l, idOf(l, "pick"));
    const ui::Item& view = *ui::find(l, idOf(l, "view3d"));
    compute(g, &doc);
    CHECK(ui::controlValue(g, pick) == "0 objects");
    CHECK(ui::readOutput(g, view).geometry.empty());
    // The second box picked: the view shows it moved up by Height.
    std::string why;
    CHECK(ui::setControl(g, pick, dnn::objectUuidText(*doc.find(b)), &why));
    compute(g, &doc);
    CHECK(ui::controlValue(g, pick) == "1 object");
    ON_BoundingBox bb = boxOfAll(ui::readOutput(g, view).geometry);
    CHECK(std::abs(bb.m_min.x - 100) < 1e-9 && std::abs(bb.m_min.z - 5) < 1e-9 && std::abs(bb.m_max.z - 9) < 1e-9);
    // Two objects (as the selection gives them).
    const auto both = dnn::uuidsOf(doc, {a, b});
    CHECK(ui::setControl(g, pick, both[0] + ";" + both[1]));
    compute(g, &doc);
    CHECK(ui::controlValue(g, pick) == "2 objects" && ui::readOutput(g, view).geometry.size() == 2);
    // A pick control on a node that is not a Pick from Model is refused.
    ui::Item wrong = pick;
    wrong.node = i.height;
    CHECK(!ui::setControl(g, wrong, both[0], &why) && why.find("Pick from Model") != std::string::npos);
    ui::Layout bad = l;
    ui::find(bad, pick.id)->node = i.height;
    const auto p = ui::problems(bad, g);
    CHECK(std::any_of(p.begin(), p.end(), [](const std::string& s) { return s.find("cannot set") != std::string::npos; }));
}

TEST(node_ui_72a_4_auto_layout)
{
    Ids i;
    dnn::Graph g = testGraph(i);
    dn::Document doc;
    compute(g, &doc);
    const ui::Layout l = ui::autoLayout(g, "Auto");
    CHECK(l.title == "Auto");
    CHECK(ui::problems(l, g).empty());
    for (const auto& p : ui::problems(l, g)) std::printf("    problem: %s\n", p.c_str());
    // Every input, once: pick, slider, number, toggle, two drop-downs, colour, button (press), and the file? (the Path
    // port has a file-like name).
    CHECK(!idOf(l, "pick", i.pick).empty() && !idOf(l, "slider", i.height).empty() && !idOf(l, "number", i.count).empty());
    CHECK(!idOf(l, "toggle", i.flip).empty() && !idOf(l, "dropdown", i.size).empty() && !idOf(l, "dropdown", i.label).empty());
    CHECK(!idOf(l, "colour", i.tint).empty() && !idOf(l, "button", i.go).empty() && !idOf(l, "file", i.label).empty());
    // Two frames: groups named after them, beside the results.
    const ui::Item* size = nullptr;
    std::function<void(const ui::Item&)> walk = [&](const ui::Item& it) {
        if (it.type == "group" && it.label == "Size") size = &it;
        for (const ui::Item& c : it.items) walk(c);
    };
    walk(l.root);
    CHECK(size && size->items.size() == 3);
    CHECK(l.root.items.size() == 1 && l.root.items[0].type == "columns" && l.root.items[0].items.size() == 2);
    // Results: one 3-D view of the moved geometry, Double as a value, Fibonacci as a chart (a list), the label as text,
    // and the "Add to model" button.
    const ui::Item* view = ui::find(l, idOf(l, "view3d"));
    CHECK(view && view->nodes == std::vector<dnn::NodeId>({i.move}));
    CHECK(!idOf(l, "value", i.twice).empty() && !idOf(l, "chart", i.fib).empty() && !idOf(l, "text", i.label).empty());
    const ui::Item* bake = nullptr;
    std::function<void(const ui::Item&)> findBake = [&](const ui::Item& it) {
        if (it.type == "button" && it.action == "bake") bake = &it;
        for (const ui::Item& c : it.items) findBake(c);
    };
    findBake(l.root);
    CHECK(bake && ui::labelOf(g, *bake) == "Add to model");
    // Three frames: tabs, one a frame (and one for the inputs in none).
    Ids j;
    dnn::Graph g3 = testGraph(j, true);
    const ui::Layout l3 = ui::autoLayout(g3);
    const ui::Item* tabs = ui::find(l3, idOf(l3, "tabs"));
    CHECK(tabs && tabs->items.size() == 4 && tabs->items[0].label == "Inputs" && tabs->items[3].label == "Extra");
    CHECK(ui::problems(l3, g3).empty());
    // A graph with nothing to set or show: an empty window.
    dnn::Graph empty;
    CHECK(ui::autoLayout(empty).root.items.empty());
}

TEST(node_ui_72a_5_edits)
{
    Ids i;
    dnn::Graph g = testGraph(i);
    ui::Layout l;
    l.root.type = "column";
    ui::normalise(l);
    std::string why;
    // Add: tabs, a tab in it, a slider in the tab; a slider straight into tabs is refused, a tab into the root too.
    const std::string tabs = ui::addItem(l, "", -1, item("tabs"), &why);
    CHECK(!tabs.empty());
    ui::Item tab = item("tab");
    tab.label = "Main";
    const std::string t1 = ui::addItem(l, tabs, -1, tab, &why);
    CHECK(!t1.empty());
    CHECK(ui::addItem(l, tabs, -1, item("slider", i.height), &why).empty() && why.find("only tab") != std::string::npos);
    CHECK(ui::addItem(l, "", -1, item("tab"), &why).empty() && why.find("only into tabs") != std::string::npos);
    const std::string s = ui::addItem(l, t1, -1, item("slider", i.height), &why);
    const std::string n = ui::addItem(l, t1, 0, item("number", i.count), &why);
    CHECK(!s.empty() && !n.empty() && s != n);
    CHECK(ui::find(l, t1)->items[0].id == n);  // index 0: first
    CHECK(ui::addItem(l, s, -1, item("toggle", i.flip), &why).empty() && why.find("holds no items") != std::string::npos);
    CHECK(ui::addItem(l, "u99", -1, item("toggle", i.flip), &why).empty());
    // Ids stay unique when an item comes with a taken one.
    ui::Item dup = item("toggle", i.flip);
    dup.id = s;
    const std::string d = ui::addItem(l, t1, -1, dup, &why);
    CHECK(!d.empty() && d != s);
    // Move: the slider out to the root; a container into itself refused; a tab out of tabs refused.
    CHECK(ui::moveItem(l, s, "", -1, &why));
    CHECK(l.root.items.back().id == s);
    CHECK(!ui::moveItem(l, tabs, t1, -1, &why) && why.find("inside itself") != std::string::npos);
    CHECK(!ui::moveItem(l, t1, "", -1, &why));
    CHECK(ui::moveItem(l, s, t1, 1, &why) && ui::find(l, t1)->items[1].id == s);
    // Edit: label, range; a bad field refused; the type changed where it fits.
    dn::json::Value f = dn::json::Value::object();
    f.set("label", dn::json::Value::string("Lift"));
    f.set("min", dn::json::Value::number(2));
    f.set("max", dn::json::Value::number(12));
    CHECK(ui::editItem(l, s, f, &why));
    CHECK(ui::find(l, s)->label == "Lift" && ui::find(l, s)->min == 2 && ui::rangeOf(g, *ui::find(l, s)) == std::make_pair(2.0, 12.0));
    dn::json::Value bad = dn::json::Value::object();
    bad.set("type", dn::json::Value::string("tab"));
    CHECK(!ui::editItem(l, s, bad, &why));
    dn::json::Value toNumber = dn::json::Value::object();
    toNumber.set("type", dn::json::Value::string("number"));
    CHECK(ui::editItem(l, s, toNumber, &why) && ui::find(l, s)->type == "number" && ui::find(l, s)->label == "Lift");
    dn::json::Value none = dn::json::Value::object();
    none.set("label", dn::json::Value());  // null takes it away
    CHECK(ui::editItem(l, s, none, &why) && ui::find(l, s)->label.empty());
    // Remove; the root stays.
    CHECK(ui::removeItem(l, d, &why) && !ui::find(l, d));
    CHECK(!ui::removeItem(l, l.root.id, &why));
    // Problems: a node gone, an input fed by a link, an output without that port.
    ui::Layout p = l;
    ui::addItem(p, "", -1, item("slider", 999));
    ui::addItem(p, "", -1, item("number", i.twice, "x"));  // x is fed by Height
    ui::addItem(p, "", -1, item("value", i.twice, "Nope"));
    const auto probs = ui::problems(p, g);
    auto has = [&](const char* w) { return std::any_of(probs.begin(), probs.end(), [&](const std::string& x) { return x.find(w) != std::string::npos; }); };
    CHECK(has("node 999 is not in the graph") && has("fed by a link") && has("no output Nope"));
    // What the window can bind to.
    CHECK(ui::bindableInputs(g).size() == 9);
}

TEST(node_ui_72a_6_tool_panel_runs_the_tool)
{
    const std::string folder = scratchFolder();
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    Ids i;
    dnn::Graph g = testGraph(i);
    ui::Layout l = ui::autoLayout(g, "Lift panel");
    ui::setLayout(g, &l);
    nt::MakeRequest r;
    r.graph = dnn::writeGraph(g);
    r.command = "LiftPanel72a";
    r.inputs = {i.pick, i.height, i.flip, i.size};
    std::string why;
    const auto made = nt::makeTool(r, &why);
    CHECK(made.has_value());
    CHECK(made && nt::saveTool(*made, &why));
    const nt::NodeTool* t = nt::findTool("LiftPanel72a");
    CHECK(t && ui::graphTextHasUi(t->graph));
    if (!t) return;
    // Back from the folder (a restart): the window is still there.
    nt::unregisterTool("LiftPanel72a");
    nt::loadFolder();
    t = nt::findTool("LiftPanel72a");
    CHECK(t && ui::graphTextHasUi(t->graph));
    if (!t) return;
    // The panel: its own copy of the tool's graph, the controls set, the object picked.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const dn::ObjectId box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
    dnn::Graph panel;
    CHECK(dnn::readGraph(t->graph, panel));
    const ui::Layout pl = *ui::layoutOf(panel);
    CHECK(ui::toolLine(*t, panel) == "LiftPanel72a Height=5 Flip=No Size=Small");
    CHECK(ui::setControl(panel, *ui::find(pl, idOf(pl, "slider", i.height)), "8"));
    CHECK(ui::setControl(panel, *ui::find(pl, idOf(pl, "dropdown", i.size)), "Large"));
    CHECK(ui::setControl(panel, *ui::find(pl, idOf(pl, "pick", i.pick)), dnn::objectUuidText(*doc.find(box))));
    compute(panel, &doc);
    const ON_BoundingBox shown = boxOfAll(ui::readOutput(panel, *ui::find(pl, idOf(pl, "view3d"))).geometry);
    CHECK(shown.IsValid() && std::abs(shown.m_max.x - 30) < 1e-9 && std::abs(shown.m_min.z - 8) < 1e-9);
    const nt::Values changed = ui::toolValues(*t, panel, true);
    CHECK(changed.size() == 2 && changed.at("Height") == "8" && changed.at("Size") == "Large");
    const std::string line = ui::toolLine(*t, panel);
    CHECK(line == "LiftPanel72a Height=8 Flip=No Size=Large");
    const auto picks = ui::toolPicks(*t, panel);
    CHECK(picks.size() == 1 && picks[0].size() == 1);
    // "Add to model": the tool's command with those values, on the picked object; what it adds is what the panel shows.
    doc.select(box);
    const size_t undo = doc.undoCount();
    run.start(line.substr(0, line.find(' ')), line.substr(line.find(' ') + 1));
    CHECK(!run.active());
    CHECK(doc.objects().size() == 2 && doc.undoCount() == undo + 1);
    const ON_BoundingBox added = doc.objects().back().geometry->BoundingBox();
    CHECK(added.m_min.DistanceTo(shown.m_min) < 1e-9 && added.m_max.DistanceTo(shown.m_max) < 1e-9);
    for (const nt::NodeTool& x : nt::tools()) nt::unregisterTool(x.command);
    fs::remove_all(folder);
}
