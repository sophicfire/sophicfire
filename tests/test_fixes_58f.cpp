// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 58F (docs/commands/batch58_plan.md, the lists found writing the books): whole command lines typed on the command
// line, several inputs typed at one prompt, Circle Vertical=Yes, Grid ShowWorldAxes, distinct new layer colours, Offset
// with several curves, SetView World Top, SelSolid, ExplodeBlock, the rounded Rectangle node, build's "collapsed".
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <tuple>
#include <string>
#include <vector>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/GridSnap.h"
#include "core/LayerNames.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/Json.h"
#include "core/nodes/KindsCommon.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// A runner with the command line's player, as the window has it.
struct Line {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    std::vector<std::string> ops;
    Line()
    {
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setViewActions([this](const std::string& op, double) {
            ops.push_back(op);
            return true;
        });
    }
    const dn::Object* newest() const { return doc.objects().empty() ? nullptr : &doc.objects().back(); }
    int count(bool (*is)(const ON_Geometry*)) const
    {
        int n = 0;
        for (const auto& o : doc.objects()) n += is(o.geometry.get());
        return n;
    }
};
bool isCurve(const ON_Geometry* g) { return ON_Curve::Cast(g) != nullptr; }
bool isBrep(const ON_Geometry* g) { return ON_Brep::Cast(g) != nullptr; }
}  // namespace

// The words of one prompt's line: numbers, points, Name=Value and the prompt's own option names are split; a line with
// any other word (a layer's name, text) or quotes is one input.
TEST(fixes_58f_typed_input_words)
{
    dn::Prompt p;
    p.options = {{"Solid", "No"}, {"BothSides", "No"}};
    CHECK((dn::typedInputWords("0,0,0 40,30,0 20", p) == std::vector<std::string>{"0,0,0", "40,30,0", "20"}));
    CHECK((dn::typedInputWords("Solid=Yes 10", p) == std::vector<std::string>{"Solid=Yes", "10"}));
    CHECK((dn::typedInputWords("solid 10 Enter", p) == std::vector<std::string>{"solid", "10", "Enter"}));
    CHECK((dn::typedInputWords("r10,0 @5<45 -2.5e1", p).size() == 3));
    CHECK(dn::typedInputWords("my layer", p).empty());
    CHECK(dn::typedInputWords("\"a b\" 3", p).empty());
    CHECK(dn::typedInputWords("12", p).empty());  // one word: typed as ever
    CHECK(dn::typedInputWords("Walls 3", p).empty());
}

// A whole command line typed: the name, then its inputs; options after the name; refused words say only why.
TEST(fixes_58f_whole_line_typed)
{
    Line l;
    CHECK(l.player.playTyped("Box 0,0,0 40,30,0 20"));
    CHECK(!l.run.active() && !l.player.playing());
    CHECK(l.count(isBrep) == 1);
    if (const auto* b = l.newest() ? ON_Brep::Cast(l.newest()->geometry.get()) : nullptr) {
        const ON_BoundingBox bb = b->BoundingBox();
        CHECK(bb.m_max.DistanceTo(P(40, 30, 20)) < 1e-9 && bb.m_min.DistanceTo(P(0, 0, 0)) < 1e-9);
    }
    CHECK(!has(l.said, "ReadCommandFile") && !has(l.said, "not implemented"));
    // Options with the name.
    CHECK(l.player.playTyped("Circle Vertical=Yes 0,0,0 0,0,5"));
    const auto* c = l.newest() ? ON_Curve::Cast(l.newest()->geometry.get()) : nullptr;
    ON_Arc circle;
    CHECK(c && c->IsArc(nullptr, &circle, 1e-9) && std::abs(circle.Radius() - 5) < 1e-9 && std::abs(circle.Normal().z) < 1e-9);
    CHECK(!has(l.said, "not implemented"));
    // A line left short: the command waits for the rest, the user's to give.
    CHECK(l.player.playTyped("Line 0,0,0"));
    CHECK(l.run.active() && !l.player.playing());
    l.run.typed("10,0,0");
    CHECK(!l.run.active() && l.count(isCurve) == 2);
    // A word the command does not take: said as when typed alone (no file's "stopped at line"); the command waits on.
    l.said.clear();
    l.player.playTyped("Box 0,0,0 nonsense");
    CHECK(has(l.said, "Unknown input: \"nonsense\"") && !has(l.said, "stopped at line") && !has(l.said, "ReadCommandFile"));
    l.run.input(dn::Input::escape());
    // An unknown command's name stops the line with only why.
    l.said.clear();
    CHECK(!l.player.playTyped("NoSuchCommand 1 2"));
    CHECK(!l.run.active() && !has(l.said, "stopped at line"));
}

// Circle given Vertical=Yes with its name (the menu's way); Vertical=No stays flat.
TEST(fixes_58f_circle_vertical)
{
    Line l;
    l.run.start("Circle", "Vertical=Yes");
    CHECK(l.run.active() && !has(l.said, "not implemented"));
    l.run.typed("0,0,0");
    l.run.typed("0,0,4");
    const auto* c = l.newest() ? ON_Curve::Cast(l.newest()->geometry.get()) : nullptr;
    ON_Arc circle;
    CHECK(c && c->IsArc(nullptr, &circle, 1e-9) && std::abs(circle.Normal().z) < 1e-9);
    l.run.start("Circle", "Vertical=No");
    l.run.typed("0,0,0");
    l.run.typed("3,0,0");
    c = l.newest() ? ON_Curve::Cast(l.newest()->geometry.get()) : nullptr;
    CHECK(c && c->IsArc(nullptr, &circle, 1e-9) && std::abs(std::abs(circle.Normal().z) - 1) < 1e-9);
    CHECK(!has(l.said, "not implemented"));
}

// SetView World Top, its words given one by one as a typed line gives them; CPlane World Top as before.
TEST(fixes_58f_setview_world_top)
{
    Line l;
    CHECK(l.player.playTyped("SetView World Top"));
    CHECK(!l.run.active());
    bool top = false;
    for (const auto& o : l.ops) top = top || o == "setview:top";
    CHECK(top);
    l.ops.clear();
    l.run.start("SetView", "World Front");
    for (const auto& o : l.ops) top = top || o == "setview:front";
    CHECK(!l.ops.empty() && l.ops.back() == "setview:front");
}

// Grid's ShowWorldAxes: the icon in the viewport's corner, kept where openNURBS keeps it.
TEST(fixes_58f_grid_world_axes)
{
    dn::GridSettings g;
    CHECK(g.showWorldAxes);
    g.showWorldAxes = false;
    ON_3dmView v;
    dn::gridToView(g, v);
    CHECK(!v.m_bShowWorldAxes && v.m_bShowConstructionAxes);
    CHECK(!dn::gridFromView(v).showWorldAxes && dn::gridFromView(v).showAxes);
    CHECK(has(dn::gridSummary(g), "world axes icon off"));

    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::GridSnapState state;
    run.setGridSnapHooks([&] { return std::optional<dn::GridSnapState>(state); }, [&](const dn::GridSnapState& s, bool) { state = s; });
    run.start("GridOptions", "ShowWorldAxes=No");
    CHECK(!run.active() && !state.grid.showWorldAxes && state.grid.showAxes);
    run.start("GridOptions", "ShowAxes=No");
    CHECK(!state.grid.showAxes && !state.grid.showWorldAxes);
}

// New layers one after another each get a colour of their own (they were all the same teal once renamed).
TEST(fixes_58f_new_layer_colours)
{
    dn::Document doc;
    std::set<std::tuple<int, int, int>> colours;
    for (const char* name : {"Walls", "Roof", "Floor", "Glass"}) {
        dn::Layer l = doc.newLayer();
        l.name = name;
        doc.addLayer(l);
        colours.insert({l.color.Red(), l.color.Green(), l.color.Blue()});
    }
    CHECK(colours.size() == 4);
    // Through the command: two ChangeLayer New in a row.
    Line line;
    CHECK(line.player.playTyped("Box 0,0,0 1,1,0 1"));
    line.doc.setSelection({line.newest()->id});
    CHECK(line.player.playTyped("ChangeLayer New Walls"));
    line.doc.setSelection({line.newest()->id});
    CHECK(line.player.playTyped("ChangeLayer New Roof"));
    const int a = dn::findLayer(line.doc, "Walls"), b = dn::findLayer(line.doc, "Roof");
    CHECK(a >= 0 && b >= 0);
    if (a >= 0 && b >= 0) CHECK(line.doc.layers()[size_t(a)].color != line.doc.layers()[size_t(b)].color);
}

// Offset with several curves selected offsets each of them.
TEST(fixes_58f_offset_several_curves)
{
    Line l;
    for (double x : {0.0, 30.0}) {
        ON_Polyline pl;
        for (const auto& p : {P(x, 0), P(x + 10, 0), P(x + 10, 6), P(x, 6), P(x, 0)}) pl.Append(p);
        l.doc.add(ON_PolylineCurve(pl));
    }
    std::vector<dn::ObjectId> all;
    for (const auto& o : l.doc.objects()) all.push_back(o.id);
    l.doc.setSelection(all);
    l.run.typed("Offset");
    l.run.typed("1");
    l.run.input(dn::Input::picked(P(5, 3)));  // inside the first
    CHECK(!l.run.active());
    CHECK(l.count(isCurve) == 4);
    // Both offsets inward, as the first.
    int inside = 0;
    for (size_t i = 2; i < l.doc.objects().size(); ++i) {
        const ON_BoundingBox bb = l.doc.objects()[i].geometry->BoundingBox();
        inside += std::abs(bb.Diagonal().x - 8) < 1e-6 && std::abs(bb.Diagonal().y - 4) < 1e-6;
    }
    CHECK(inside == 2);
}

// SelSolid: closed polysurfaces only.
TEST(fixes_58f_sel_solid)
{
    Line l;
    CHECK(l.player.playTyped("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId box = l.newest()->id;
    const bool plane = l.player.playTyped("Plane 20,0,0 30,10,0");
    CHECK(plane);
    if (!plane) std::printf("    said: %s\n", l.said.c_str());
    l.doc.add(ON_LineCurve(P(0, 20), P(10, 20)));
    l.doc.clearSelection();
    l.run.start("SelSolid");
    CHECK(l.doc.selected().size() == 1 && l.doc.selected()[0] == box);
}

// ExplodeBlock: an instance of a block that holds another block's instances, all the way to plain geometry.
TEST(fixes_58f_explode_block_nested)
{
    Line l;
    dn::BlockDefinition bolt;
    bolt.id = ON_CreateId();
    bolt.name = "Bolt";
    dn::BlockMember c;
    c.object.geometry = std::make_shared<ON_ArcCurve>(ON_Circle(P(0, 0), 0.5));
    bolt.members = {c};
    l.doc.setBlock(bolt);
    dn::BlockDefinition plate;
    plate.id = ON_CreateId();
    plate.name = "Plate";
    dn::BlockMember line;
    line.object.geometry = std::make_shared<ON_LineCurve>(P(0, 0), P(6, 0));
    plate.members.push_back(line);
    for (double x : {1.5, 4.5}) {
        auto ref = std::make_shared<ON_InstanceRef>();
        ref->m_instance_definition_uuid = bolt.id;
        ref->m_xform = ON_Xform::TranslationTransformation(x, 1.5, 0);
        dn::BlockMember b;
        b.object.geometry = ref;
        plate.members.push_back(b);
    }
    l.doc.setBlock(plate);
    const dn::ObjectId id = dn::addInstance(l.doc, plate.id, ON_Xform::TranslationTransformation(10, 0, 0));
    l.doc.setSelection({id});
    l.run.start("ExplodeBlock");
    CHECK(!l.run.active());
    int refs = 0, curves = 0;
    for (const auto& o : l.doc.objects()) {
        refs += dn::instanceRef(o) != nullptr;
        curves += ON_Curve::Cast(o.geometry.get()) != nullptr;
    }
    CHECK(refs == 0 && curves == 3);
    CHECK(l.doc.selected().size() == 3);
    CHECK(has(l.said, "2 nested instances"));
}

// The Rectangle node with a corner radius: four lines and four arcs, the length right, and quick.
TEST(fixes_58f_rounded_rectangle_node)
{
    const char* request = R"({"nodes": [
        {"name": "r", "kind": "curve.rect", "set": {"X Size": "10", "Y Size": "6", "Radius": "1"}},
        {"name": "many", "kind": "curve.rect", "set": {"X Size": "10", "Y Size": "6", "Radius": [0.5, 1, 1.5, 2, 2.5]}}]})";
    dn::Document model;
    dn::nodes::Graph g;
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    std::string why;
    const auto req = dn::json::parse(request, &why);
    CHECK(req.has_value());
    if (!req) return;
    const auto built = dn::nodes::buildGraph(g, *req);
    CHECK(built.ok);
    if (!built.ok) return;
    dn::nodes::Evaluator ev(g);
    const auto t0 = std::chrono::steady_clock::now();
    ev.runAll(ctx);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    const auto* s = g.state(dn::nodes::findNamedNode(g, "r"));
    CHECK(s && s->error.empty() && !s->outputs.empty() && s->outputs[0].size() == 1);
    if (!s || s->outputs.empty() || s->outputs[0].empty()) return;
    const auto* c = ON_Curve::Cast(dn::nodes::kindlib::geometryOf(s->outputs[0][0]));
    CHECK(c && c->IsClosed());
    double len = 0;
    if (c) {  // sampled finely: the polyline's length is a hair under the curve's
        const ON_Interval d = c->Domain();
        ON_3dPoint prev = c->PointAtStart();
        for (int i = 1; i <= 20000; ++i) {
            const ON_3dPoint p = c->PointAt(d.ParameterAt(i / 20000.0));
            len += p.DistanceTo(prev);
            prev = p;
        }
    }
    CHECK(std::abs(len - (2 * (10 + 6) - 8 * 1 + 2 * ON_PI * 1)) < 1e-3);
    const auto* m = g.state(dn::nodes::findNamedNode(g, "many"));
    CHECK(m && m->error.empty() && m->outputs[0].size() == 5);
    CHECK(ms < 200);
    // build's "collapsed": the node drawn as its title bar.
    const auto req2 = dn::json::parse(R"({"nodes": [{"name": "r", "collapsed": true}]})", &why);
    CHECK(req2 && dn::nodes::buildGraph(g, *req2).ok);
    CHECK(g.node(dn::nodes::findNamedNode(g, "r"))->collapsed);
}
