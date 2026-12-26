// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card TOOL-IF (docs/commands/tool_interface.md): a node tool's parameter interface and what it reports. A graph with no
// value nodes at all (Pick from Model -> Scale -> a subnet that moves up -> Volume and Area) is saved as the tool Lifted:
// the Scale node's Factor and the Z of a Vector node inside the subnet are made options by naming them, with a range and
// a line of help; Volume and Area are what it reports. Its runs give the sizes worked out on paper (a box of 10 scaled by
// F: volume (10 F)^3, area 6 (10 F)^2, standing Z up) and say them; a value outside the range is refused; a live result's
// options are read and set in the tool's own words, its reports follow, and undo brings both back. All files go to a
// scratch folder (never the user's settings).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CommandSchema.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/NodeTools.h"
#include "core/ObjectDesign.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/ModelRefs.h"
#include "core/nodes/NodeFile.h"
#include "core/nodes/NodeKinds.h"
#include "core/nodes/Subnet.h"
#include "testing.h"

namespace nt = dn::nodetools;
namespace dnn = dn::nodes;

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

std::unique_ptr<ON_Brep> boxB(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

struct Ids {
    dnn::NodeId pick = 0, scale = 0, sub = 0, vecInside = 0, moveInside = 0, volume = 0, area = 0;
};

// Pick (Shape) -> Scale about the origin (Factor 2, not linked) -> subnet Lift [Vector (Z 10, not linked) -> Move] ->
// Volume, Area. No number, slider or list node anywhere.
std::string liftedGraph(Ids* out = nullptr)
{
    dnn::Graph g;
    Ids i;
    i.pick = g.add("model.pick", 0, 0);
    i.scale = g.add("xf.scale", 300, 0);
    const dnn::NodeId vec = g.add("vector", 300, 200);
    const dnn::NodeId move = g.add("xf.move", 600, 0);
    i.volume = g.add("srf.volume", 900, 0);
    i.area = g.add("srf.area", 900, 200);
    g.setProp(i.pick, "name", "Shape");
    g.setValue(i.scale, "Factor", {dnn::Value::number(2)});
    g.setValue(vec, "Z", {dnn::Value::number(10)});
    g.connect(i.pick, "Geometry", i.scale, "Geometry");
    g.connect(i.scale, "Geometry", move, "Geometry");
    g.connect(vec, "Vector", move, "Motion");
    g.connect(move, "Geometry", i.volume, "Geometry");
    g.connect(move, "Geometry", i.area, "Geometry");
    std::string why;
    i.sub = dnn::makeSubnet(g, {vec, move}, "Lift", &why);
    CHECK(i.sub != 0);
    if (!i.sub) std::printf("    makeSubnet: %s\n", why.c_str());
    dnn::Graph inner;
    CHECK(dnn::innerGraphOf(g, i.sub, inner));
    for (const dnn::Node& n : inner.nodes()) {
        if (n.kind == "vector") i.vecInside = n.id;
        if (n.kind == "xf.move") i.moveInside = n.id;
    }
    for (dnn::NodeId n : {i.pick, i.scale, i.volume, i.area}) g.setPreview(n, false);
    g.setPreview(i.sub, true);
    if (out) *out = i;
    return dnn::writeGraph(g);
}

nt::MakeRequest liftedRequest(Ids* ids = nullptr)
{
    Ids i;
    nt::MakeRequest r;
    r.graph = liftedGraph(&i);
    r.command = "Lifted";
    r.name = "Lifted";
    nt::MakeRequest::Expose scale;
    scale.node = i.scale;
    scale.port = "Factor";
    scale.name = "Scale";
    scale.help = "how many times larger";
    scale.min = 0.1;
    scale.max = 10;
    nt::MakeRequest::Expose rise;
    rise.inside = {i.sub};
    rise.node = i.vecInside;
    rise.port = "Z";
    rise.name = "Rise";
    r.expose = {scale, rise};
    nt::ToolOutput vol;
    vol.node = i.volume;
    vol.port = "Volume";
    vol.help = "the result's volume";
    nt::ToolOutput skin;
    skin.node = i.area;  // its first output
    skin.name = "Skin";
    r.outputs = {vol, skin};
    if (ids) *ids = i;
    return r;
}

std::string scratchFolder()
{
    char tmpl[] = "/tmp/dntoolif-test-XXXXXX";
    const char* d = mkdtemp(tmpl);
    return d ? std::string(d) : std::string("/tmp/dntoolif-test");
}

void saveLifted(const std::string& folder)
{
    for (const nt::NodeTool& t : nt::tools()) nt::unregisterTool(t.command);
    nt::setFolder(folder);
    std::string why;
    const auto t = nt::makeTool(liftedRequest(), &why);
    CHECK(t.has_value());
    if (!t) std::printf("    makeTool: %s\n", why.c_str());
    if (t) CHECK(nt::saveTool(*t, &why));
}

struct S {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId box = 0;
    S()
    {
        nt::forgetValues();
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        box = doc.add(*boxB(0, 0, 0, 10, 10, 10));
    }
    std::vector<dn::ObjectId> made() const
    {
        std::vector<dn::ObjectId> v;
        for (const dn::Object& o : doc.objects())
            if (o.id != box) v.push_back(o.id);
        return v;
    }
    ON_BoundingBox boxOf(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o && o->geometry ? o->geometry->BoundingBox() : ON_BoundingBox();
    }
};

// The box of 10 scaled by f about the origin and lifted by z.
bool isLifted(const ON_BoundingBox& b, double f, double z)
{
    return b.IsValid() && b.m_min.DistanceTo(P(0, 0, z)) < 1e-9 && b.m_max.DistanceTo(P(10 * f, 10 * f, 10 * f + z)) < 1e-9;
}

std::string valueOf(const std::vector<std::pair<std::string, std::string>>& r, const std::string& name)
{
    for (const auto& [n, v] : r)
        if (n == name) return v;
    return "?";
}

bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

}  // namespace

TEST(tool_if_1_inputs_named_and_the_record)
{
    Ids ids;
    dnn::Graph g;
    CHECK(dnn::readGraph(liftedGraph(&ids), g));
    // Nothing is an option by itself (no value node); the geometry input is.
    const auto c = nt::candidateInputs(g);
    CHECK(c.size() == 1 && c[0].kind == nt::ToolInput::Kind::Geometry);
    // What can be named: the Scale's Factor, and inside the subnet the Vector's X, Y, Z; never a linked input, a point.
    const auto e = nt::exposableInputs(g);
    auto find = [&](dnn::NodeId node, const std::string& port, bool inside) -> const nt::ToolInput* {
        for (const nt::ToolInput& i : e)
            if (i.node == node && i.port == port && i.inside.empty() != inside) return &i;
        return nullptr;
    };
    const nt::ToolInput* factor = find(ids.scale, "Factor", false);
    const nt::ToolInput* z = find(ids.vecInside, "Z", true);
    CHECK(factor && factor->kind == nt::ToolInput::Kind::Number && factor->def == "2" && factor->exposed);
    CHECK(z && z->def == "10" && z->inside == std::vector<dnn::NodeId>({ids.sub}));
    if (z) CHECK(z->where() == "node " + std::to_string(ids.sub) + "/" + std::to_string(ids.vecInside) + " Z");
    CHECK(!find(ids.scale, "Geometry", false) && !find(ids.scale, "Center", false));
    CHECK(!find(ids.moveInside, "Motion", true));

    // Made with them.
    std::string why;
    const auto t = nt::makeTool(liftedRequest(), &why);
    CHECK(t.has_value());
    if (!t) {
        std::printf("    makeTool: %s\n", why.c_str());
        return;
    }
    CHECK(t->inputs.size() == 3 && t->geometryInputs().size() == 1);
    const nt::ToolInput* scale = t->option("Scale");
    const nt::ToolInput* rise = t->option("Rise");
    CHECK(scale && scale->exposed && scale->min == 0.1 && scale->max == 10 && scale->help == "how many times larger" && scale->def == "2");
    CHECK(rise && rise->exposed && rise->inside.size() == 1 && rise->def == "10" && !std::isfinite(rise->max));
    CHECK(t->outputs.size() == 2 && t->outputs[0].name == "Volume" && t->outputs[1].name == "Skin" && t->outputs[1].port == "Area");

    // Refused, each with its reason.
    auto refused = [&](const std::function<void(nt::MakeRequest&, const Ids&)>& change, const std::string& word) {
        Ids i;
        nt::MakeRequest r = liftedRequest(&i);
        change(r, i);
        std::string w;
        const bool ok = !nt::makeTool(r, &w) && has(w, word);
        if (!ok) std::printf("    expected a refusal with \"%s\": %s\n", word.c_str(), w.c_str());
        return ok;
    };
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].port = "Geometry"; }, "linked"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].port = "Amount"; }, "it has Geometry, Center, Factor"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].port = "Center"; }, "Point or Colour node"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].node = 9999; }, "no such node"));
    CHECK(refused([](nt::MakeRequest& r, const Ids& i) { r.expose[1].inside = {i.scale}; }, "not a subnet"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].min = 3; }, "outside the range"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[0].min = 8, r.expose[0].max = 1; }, "above its most"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.expose[1].name = "Scale"; }, "two inputs are named Scale"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.help["Width"] = "?"; }, "no option Width (it has: Scale, Rise)"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.ranges["Width"] = {0, 1}; }, "no option Width"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.outputs[0].node = 9999; }, "no node 9999"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.outputs[0].port = "Weight"; }, "it has Volume, Centroid"));
    CHECK(refused([](nt::MakeRequest& r, const Ids&) { r.outputs[1].name = "Volume"; }, "two outputs are named Volume"));
    // Help and a range by an option's name (also for one named in the same request).
    {
        nt::MakeRequest r = liftedRequest();
        r.help["rise"] = "how far up";
        r.ranges["Rise"] = {0, 50};
        const auto t2 = nt::makeTool(r, &why);
        CHECK(t2 && t2->option("Rise")->help == "how far up" && t2->option("Rise")->min == 0 && t2->option("Rise")->max == 50);
    }

    // The record: version 2, written and read back the same.
    const dn::json::Value rec = nt::toolJson(*t);
    CHECK(rec.num("version") == 2);
    nt::NodeTool back;
    CHECK(nt::readTool(rec, back, &why));
    CHECK(back.inputs.size() == 3 && back.outputs.size() == 2);
    if (back.inputs.size() == 3 && back.outputs.size() == 2) {
        CHECK(back.inputs[1].exposed && back.inputs[1].port == "Factor" && back.inputs[1].help == scale->help && back.inputs[1].min == 0.1 && back.inputs[1].max == 10);
        CHECK(back.inputs[2].exposed && back.inputs[2].inside == rise->inside && back.inputs[2].node == ids.vecInside);
        CHECK(back.outputs[0].node == ids.volume && back.outputs[0].help == "the result's volume" && back.outputs[1].name == "Skin");
    }
    // A record naming a node inside that is not there is refused.
    {
        nt::NodeTool broken = *t;
        broken.inputs[2].node = 9999;
        CHECK(!nt::readTool(nt::toolJson(broken), back, &why) && has(why, "which the graph does not have"));
    }
    // A tool with nothing of this card stays version 1 (an earlier program reads it).
    {
        dnn::Graph plain;
        const dnn::NodeId pick = plain.add("model.pick", 0, 0);
        const dnn::NodeId num = plain.add("number", 0, 100);
        const dnn::NodeId sc = plain.add("xf.scale", 300, 0);
        plain.connect(pick, "Geometry", sc, "Geometry");
        plain.connect(num, "Value", sc, "Factor");
        plain.setProp(num, "name", "Amount");
        plain.setPreview(pick, false);
        plain.setPreview(num, false);
        nt::MakeRequest r;
        r.graph = dnn::writeGraph(plain);
        r.command = "PlainScale";
        r.help["Amount"] = "the factor";
        const auto p = nt::makeTool(r, &why);
        CHECK(p.has_value());
        if (!p) std::printf("    makeTool: %s\n", why.c_str());
        if (p) {
            CHECK(nt::toolJson(*p).num("version") == 1 && p->options().size() == 1 && p->options()[0]->help == "the factor" && !p->options()[0]->exposed);
            // A value node named in expose is the option it already was (no second one), with the name, help and range given.
            nt::MakeRequest::Expose e2;
            e2.node = num;
            e2.name = "Factor";
            e2.min = 0;
            e2.max = 5;
            r.help.clear();
            r.expose = {e2};
            const auto p2 = nt::makeTool(r, &why);
            CHECK(p2 && p2->options().size() == 1 && p2->option("Factor") && !p2->option("Factor")->exposed && p2->option("Factor")->max == 5);
            // autoInputs off: only what is named.
            r.expose.clear();
            r.autoInputs = false;
            const auto p3 = nt::makeTool(r, &why);
            CHECK(p3 && p3->inputs.empty());
        }
    }
}

TEST(tool_if_2_runs_say_what_they_measured)
{
    const std::string folder = scratchFolder();
    saveLifted(folder);
    const nt::NodeTool* t = nt::findTool("Lifted");
    CHECK(t != nullptr);
    if (!t) return;
    // With the graph's own values: scaled 2, lifted 10: volume 8000, area 2400.
    {
        S s;
        s.doc.select(s.box);
        s.run.start("Lifted");
        CHECK(s.made().size() == 1);
        if (s.made().size() == 1) CHECK(isLifted(s.boxOf(s.made()[0]), 2, 10));
        CHECK(has(s.said, "Lifted: 1 objects added. Volume = 8000; Skin = 2400."));
    }
    // Typed: the Scale node's Factor and the Z inside the subnet.
    {
        S s;
        s.doc.select(s.box);
        s.run.start("Lifted", "Scale=3 Rise=4");
        CHECK(s.made().size() == 1);
        if (s.made().size() == 1) CHECK(isLifted(s.boxOf(s.made()[0]), 3, 4));
        CHECK(has(s.said, "Volume = 27000; Skin = 5400."));
        if (!has(s.said, "Volume = 27000")) std::printf("    said: %s\n", s.said.c_str());
        // One undo step.
        CHECK(s.doc.undo() && s.made().empty());
    }
    // Outside the range: refused, saying the range; nothing made.
    {
        S s;
        s.doc.select(s.box);
        s.run.start("Lifted", "Scale=20");
        CHECK(has(s.said, "Lifted: Scale is from 0.1 to 10. Nothing was made."));
        CHECK(!s.run.active() && s.made().empty());
    }
    // The same typed at its prompt: said; a value it takes given after it, the tool runs with that.
    {
        S s;
        s.run.typed("Lifted");
        s.run.typed("Scale=20");
        CHECK(has(s.said, "Scale is from 0.1 to 10") && s.run.active());
        s.run.typed("Rise=abc");
        s.run.typed("Scale=4");
        s.doc.select(s.box);
        s.run.typed("");
        CHECK(!s.run.active() && s.made().empty() && has(s.said, "Rise is a number") && has(s.said, "Nothing was made."));
        s.said.clear();
        s.doc.clearSelection();
        s.run.typed("Lifted");
        s.run.typed("Scale=20");
        s.run.typed("Scale=4");
        s.run.typed("Rise=0");
        s.doc.select(s.box);
        s.run.typed("");
        CHECK(s.made().size() == 1 && has(s.said, "Volume = 64000"));
    }
    // compute: the same, with the reports apart.
    {
        S s;
        const nt::RunResult r = nt::compute(*t, s.doc, {{dnn::objectUuidText(*s.doc.find(s.box))}}, {{"Scale", "0.5"}, {"Rise", "-3"}});
        CHECK(r.ok && r.geometry.size() == 1 && r.readouts.size() == 2);
        if (r.ok && r.geometry.size() == 1) CHECK(isLifted(r.geometry[0]->BoundingBox(), 0.5, -3));
        CHECK(valueOf(r.readouts, "Volume") == "125" && valueOf(r.readouts, "Skin") == "150");
        CHECK(nt::readoutLine(r.readouts) == "Volume = 125; Skin = 150.");
        CHECK(nt::readoutLine({}).empty());
    }
    // Described: the range and the help with each option, what it reports.
    const dn::CommandSchema sc = nt::schemaOf(*t);
    bool scaleSeen = false;
    for (const dn::SchemaOption& o : sc.options)
        if (o.name == "Scale") scaleSeen = o.kind == "number" && o.range == "0.1 to 10" && o.help == "how many times larger" && o.def == "2";
    CHECK(scaleSeen);
    CHECK(has(sc.makes, "reports Volume (the result's volume), Skin"));
    const std::string js = dn::commandSchemaJson(sc, 1);
    CHECK(has(js, "\"range\"") && has(js, "0.1 to 10") && has(js, "how many times larger"));
    const dn::CommandGuide gd = nt::guideOf(*t);
    CHECK(has(gd.notes, "Scale: how many times larger") && has(gd.notes, "After each run its answer says Volume"));
    const std::string d = nt::describe(*t);
    CHECK(has(d, "number Scale = 2 [0.1 to 10]") && has(d, "how many times larger") && has(d, "reports Volume") && has(d, "reports Skin"));
    // It comes back from the folder (a restart) with all of it.
    for (const nt::NodeTool& x : nt::tools()) nt::unregisterTool(x.command);
    CHECK(nt::findTool("Lifted") == nullptr);
    std::vector<std::string> problems;
    CHECK(nt::loadFolder(&problems) == 1 && problems.empty());
    const nt::NodeTool* again = nt::findTool("Lifted");
    CHECK(again && again->outputs.size() == 2 && again->option("Scale") && again->option("Scale")->max == 10 && again->option("Rise")->inside.size() == 1);
    {
        S s;
        s.doc.select(s.box);
        s.run.start("Lifted", "Scale=1 Rise=0");
        CHECK(s.made().size() == 1 && has(s.said, "Volume = 1000; Skin = 600."));
    }
    // What can be reported from a graph that was computed: Volume and Area among them, with what they hold now.
    {
        S s;
        const nt::RunResult r = nt::compute(*t, s.doc, {{dnn::objectUuidText(*s.doc.find(s.box))}}, {});
        const auto outs = nt::reportableOutputs(*r.graph);
        bool vol = false;
        for (const nt::ToolOutput& o : outs) vol = vol || (o.port == "Volume" && o.help == "8000");
        CHECK(vol);
    }
}

TEST(tool_if_3_live_results_in_the_tools_words)
{
    const std::string folder = scratchFolder();
    saveLifted(folder);
    S s;
    s.doc.select(s.box);
    s.run.start("Lifted", "Scale=2 Rise=1 Live=Yes");
    CHECK(s.made().size() == 1);
    if (s.made().size() != 1) return;
    const dn::ObjectId child = s.made()[0];
    CHECK(nt::isLiveResult(*s.doc.find(child)) && !nt::isLiveResult(*s.doc.find(s.box)));
    auto opts = nt::liveOptions(*s.doc.find(child));
    CHECK(opts.size() == 2 && opts["Scale"] == "2" && opts["Rise"] == "1");
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Volume") == "8000");

    // get_object's made_by: the tool's options in its words and what it reports now, with a call that changes one.
    {
        const std::string j = dn::madeByInfo(s.doc, *s.doc.find(child)).json();
        CHECK(has(j, "\"tool\"") && has(j, "\"Scale\":\"2\"") && has(j, "\"Rise\":\"1\"") && has(j, "\"Volume\":\"8000\"") && has(j, "\"Skin\":\"2400\""));
        CHECK(has(j, "change one of the tool's options") && has(j, "\\\"key\\\": \\\"Rise\\\", \\\"value\\\": \\\"1\\\""));
        if (!has(j, "\"Scale\":\"2\"") || !has(j, "change one of the tool's options")) std::printf("    made_by: %s\n", j.c_str());
    }
    // A new value in the tool's words: made again, the reports follow.
    std::string why;
    s.doc.beginUndo("set");
    CHECK(nt::setLiveOption(s.doc, child, "scale", "3", &why) == 1);
    s.doc.endUndo();
    CHECK(isLifted(s.boxOf(child), 3, 1));
    CHECK(nt::liveOptions(*s.doc.find(child))["Scale"] == "3");
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Volume") == "27000");
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Skin") == "5400");
    // The option inside the subnet.
    s.doc.beginUndo("set");
    CHECK(nt::setLiveOption(s.doc, child, "Rise", "7", &why) == 1);
    s.doc.endUndo();
    CHECK(isLifted(s.boxOf(child), 3, 7));
    // Refused: outside the range, not a number, not an option; nothing changes.
    CHECK(nt::setLiveOption(s.doc, child, "Scale", "50", &why) == 0 && has(why, "Scale is from 0.1 to 10") && why.back() != '.');
    CHECK(nt::setLiveOption(s.doc, child, "Scale", "big", &why) == 0 && has(why, "is a number"));
    CHECK(nt::setLiveOption(s.doc, child, "Width", "3", &why) == 0 && has(why, "Lifted has no option 'Width' (it has: Scale, Rise)"));
    CHECK(nt::setLiveOption(s.doc, s.box, "Scale", "3", &why) == 0 && has(why, "not a live result"));
    CHECK(isLifted(s.boxOf(child), 3, 7));
    // Undo: the result and its reports as before.
    CHECK(s.doc.undo());
    CHECK(isLifted(s.boxOf(child), 3, 1));
    CHECK(s.doc.undo());
    CHECK(isLifted(s.boxOf(child), 2, 1));
    CHECK(nt::liveOptions(*s.doc.find(child))["Scale"] == "2");
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Volume") == "8000");
    // The input object changes (a box of 20 in its place): the result follows and so do the reports.
    {
        s.doc.beginUndo("Bigger");
        s.doc.replace(s.box, *boxB(0, 0, 0, 20, 20, 20));
        s.doc.endUndo();
    }
    CHECK(std::abs(s.boxOf(child).m_max.x - 40) < 1e-9);
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Volume") == "64000");
    CHECK(s.doc.undo());
    CHECK(valueOf(nt::liveReadouts(s.doc, *s.doc.find(child)), "Volume") == "8000");

    // A tool of value nodes: a choice, a toggle and a text set by their words (not by a place in a list).
    {
        dnn::Graph g;
        const dnn::NodeId pick = g.add("model.pick", 0, 0);
        const dnn::NodeId size = g.add("input.valuelist", 0, 100);
        const dnn::NodeId up = g.add("boolean", 0, 200);
        const dnn::NodeId label = g.add("text", 0, 300);
        const dnn::NodeId expr = g.add("expression", 300, 200);
        const dnn::NodeId vec = g.add("vector", 600, 200);
        const dnn::NodeId sc = g.add("xf.scale", 300, 0);
        const dnn::NodeId mv = g.add("xf.move", 900, 0);
        g.setProp(pick, "name", "Shape");
        g.setProp(size, "name", "Size");
        g.setProp(size, "valuelist.items", "Small=1\nLarge=3");
        g.setProp(size, "valuelist.selected", "0");
        g.setProp(up, "name", "Up");
        g.setProp(label, "name", "Label");
        g.setValue(label, "Value", {dnn::Value::text("first")});
        g.setValue(expr, "Expression", {dnn::Value::text("5*a")});
        g.connect(up, "Value", expr, "a");
        g.connect(expr, "Result", vec, "Z");
        g.connect(pick, "Geometry", sc, "Geometry");
        g.connect(size, "Value", sc, "Factor");
        g.connect(sc, "Geometry", mv, "Geometry");
        g.connect(vec, "Vector", mv, "Motion");
        for (dnn::NodeId n : {pick, size, up, label, expr, vec, sc}) g.setPreview(n, false);
        nt::MakeRequest r;
        r.graph = dnn::writeGraph(g);
        r.command = "Sized";
        nt::ToolOutput said;
        said.node = label;
        said.name = "Label";
        nt::ToolOutput rise;
        rise.node = expr;
        rise.name = "Rise";
        r.outputs = {said, rise};
        const auto t = nt::makeTool(r, &why);
        CHECK(t.has_value());
        if (!t) {
            std::printf("    makeTool: %s\n", why.c_str());
            return;
        }
        CHECK(nt::saveTool(*t, &why));
        S s2;
        s2.doc.select(s2.box);
        s2.run.start("Sized", "Live=Yes");
        CHECK(s2.made().size() == 1 && has(s2.said, "Label = first; Rise = 0."));
        if (s2.made().size() != 1) return;
        const dn::ObjectId c2 = s2.made()[0];
        auto o2 = nt::liveOptions(*s2.doc.find(c2));
        CHECK(o2["Size"] == "Small" && o2["Up"] == "No" && o2["Label"] == "first");
        s2.doc.beginUndo("set");
        CHECK(nt::setLiveOption(s2.doc, c2, "Size", "Large", &why) == 1);
        CHECK(nt::setLiveOption(s2.doc, c2, "Up", "yes", &why) == 1);
        CHECK(nt::setLiveOption(s2.doc, c2, "Label", "second label", &why) == 1);
        s2.doc.endUndo();
        CHECK(isLifted(s2.boxOf(c2), 3, 5));
        o2 = nt::liveOptions(*s2.doc.find(c2));
        CHECK(o2["Size"] == "Large" && o2["Up"] == "Yes" && o2["Label"] == "second label");
        const auto rd = nt::liveReadouts(s2.doc, *s2.doc.find(c2));
        CHECK(valueOf(rd, "Label") == "second label" && valueOf(rd, "Rise") == "5");
        CHECK(nt::setLiveOption(s2.doc, c2, "Size", "Huge", &why) == 0 && has(why, "Small, Large"));
        // Still live: the parent moved, the result follows with the changed values.
        {
            std::unique_ptr<ON_Geometry> moved(s2.doc.find(s2.box)->geometry->Duplicate());
            moved->Transform(ON_Xform::TranslationTransformation(10, 0, 0));
            s2.doc.beginUndo("Move");
            s2.doc.replace(s2.box, *moved);
            s2.doc.endUndo();
        }
        CHECK(std::abs(s2.boxOf(c2).m_min.x - 30) < 1e-9 && std::abs(s2.boxOf(c2).m_min.z - 5) < 1e-9);
        CHECK(nt::liveOptions(*s2.doc.find(c2))["Label"] == "second label");
    }
}
