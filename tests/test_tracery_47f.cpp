// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 47F (docs/commands/tracery.md section 17): the construction plate and its replay, the relations (tangency,
// symmetry, bar widths), the four-stage spec changed one field at a time (only downstream made again), the tracery nodes
// and the TraceryDrawing command. DNURBS_TRACERY_OUT=dir writes the plates as SVG there (for looking at them).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Tracery.h"
#include "core/TraceryAi.h"
#include "core/TraceryBars.h"
#include "core/TraceryDesign.h"
#include "core/TraceryDoc.h"
#include "core/TraceryMotifs.h"
#include "core/TraceryPattern.h"
#include "core/TraceryPlate.h"
#include "core/TracerySolid.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::tracery;

namespace dn::nodes::kindlib {
const std::vector<std::string>& traceryWords();
}

namespace {

std::string outDir()
{
    const char* d = std::getenv("DNURBS_TRACERY_OUT");
    return d ? d : "";
}

void writeFile(const std::string& name, const std::string& text)
{
    if (outDir().empty()) return;
    std::ofstream(outDir() + "/" + name) << text;
}

int count(const std::string& s, const std::string& what)
{
    int n = 0;
    for (size_t p = s.find(what); p != std::string::npos; p = s.find(what, p + 1)) ++n;
    return n;
}

// The largest radius of an SVG <circle> drawn (the plate draws big circles as arcs, never whole).
double largestCircle(const std::string& svg)
{
    double best = 0;
    const std::regex re("<circle[^>]* r=\"([0-9.]+)\"");
    for (auto it = std::sregex_iterator(svg.begin(), svg.end(), re); it != std::sregex_iterator(); ++it) best = std::max(best, std::stod((*it)[1].str()));
    return best;
}

std::optional<Graph> designGraph(const std::string& example, const std::string& name = "T")
{
    auto s = motifExample(example);
    if (!s) return std::nullopt;
    return motifGraph(*s, name);
}

}  // namespace

TEST(tracery_47f_plate_examples)
{
    std::vector<std::pair<std::string, Graph>> graphs;
    for (const std::string& ex : exampleNames())
        if (auto g = example(ex)) graphs.push_back({"graph_" + ex, *g});
    for (const std::string& ex : motifExampleNames())
        if (auto g = designGraph(ex)) graphs.push_back({"motif_" + ex, *g});
    CHECK(graphs.size() >= 9);
    for (const auto& [name, g] : graphs) {
        const PlateSource src = plateSource(g);
        const std::vector<PlateStage> stages = plateStages(src);
        CHECK(stages.size() >= 4);
        CHECK(stages.front().kind == "given");
        // in order: given, steps, products, bars
        int phase = 0;
        bool ordered = true;
        for (const PlateStage& s : stages) {
            const int p = s.kind == "given" ? 0 : s.kind == "step" ? 1 : s.kind == "product" ? 2 : 3;
            ordered = ordered && p >= phase;
            phase = p;
        }
        CHECK(ordered);
        PlateOptions o;
        const std::string svg = plateSvg(src, o);
        CHECK(svg.rfind("<svg", 0) == 0 && svg.find("</svg>") != std::string::npos);
        // a big construction circle (the arch's, radius the span) is never drawn whole: only its used arcs
        const double panel = (o.width - 3 * o.width * 0.03) / 2;
        if (!(largestCircle(svg) <= panel * 0.56)) std::printf("    %s: a whole circle of radius %.0f px (panel %.0f)\n", name.c_str(), largestCircle(svg), panel);
        CHECK(largestCircle(svg) <= panel * 0.56);
        // letters: unique, every lettered name an item
        std::set<std::string> seen;
        for (const auto& [n, l] : plateLetters(src)) {
            CHECK(seen.insert(l).second);
            CHECK(g.item(n.substr(0, n.find('.'))) != nullptr);
        }
        // the replay: every stage draws; the letters only grow in number
        int lastDashes = -1;
        bool grows = true;
        for (size_t i = 0; i < stages.size(); ++i) {
            PlateOptions f = o;
            f.stage = int(i);
            const std::string s = plateSvg(src, f);
            CHECK(s.find("</svg>") != std::string::npos);
            if (stages[i].kind == "step") {
                const int d = count(s, "class=\"letter\"");  // the letters shown so far
                grows = grows && d >= lastDashes;
                lastDashes = d;
            }
            if (i == 3) writeFile("47f_" + name + "_stage3.svg", s);
        }
        CHECK(grows);
        writeFile("47f_" + name + ".svg", svg);
        std::printf("    %s: %zu stages, %zu letters\n", name.c_str(), stages.size(), plateLetters(src).size());
    }
}

TEST(tracery_47f_relations)
{
    auto g = example("trefoil");
    CHECK(g.has_value());
    const Evaluation e = evaluate(*g);
    const auto tc = checkTangencies(*g, e, 1e-6);
    CHECK(tc.size() >= 3);  // F to Outer, M1, M2; T between neighbours
    bool all = true;
    for (const TangencyCheck& t : tc) all = all && t.holds;
    CHECK(all);
    const SymmetryCheck s = checkSymmetry(*g, e, 1e-6);
    CHECK(s.order == 3 && s.claimed == 3 && s.holds && s.mirrors == 3);
    // a foil moved off its circle: that tangency no longer holds, and says by how much
    Evaluation bad = e;
    for (auto& [n, r] : bad.items)
        if (n == "F") r.value.r += 0.5;
    bool found = false;
    for (const TangencyCheck& t : checkTangencies(*g, bad, 1e-6))
        if (t.step == "F" && !t.holds && std::fabs(t.error - 0.5) < 1e-9) found = true;
    CHECK(found);
    // a claimed count the centre lines do not have: a circle off the axis, arrayed once about the centre
    Graph g4 = *g;
    CHECK(putLine(g4, "X = point 0 -20"));
    CHECK(putLine(g4, "Xc = circle X 6"));
    CHECK(putLine(g4, "odd: circle Xc array O 1"));
    const SymmetryCheck s4 = checkSymmetry(g4, evaluate(g4), 1e-6);
    CHECK(s4.claimed == 0 || !s4.holds);
    CHECK(s4.order == 1);
    // bars: the trimmed bars keep half the width from every centre line; a wrong half width is found
    for (const std::string& ex : motifExampleNames()) {
        auto dg = designGraph(ex);
        auto spec = motifExample(ex);
        const Evaluation de = evaluate(*dg);
        const auto sk = skeletonOf(de);
        const BarRegions r = trimBars(sk, spec->bar, 1);
        if (!r.ok()) continue;
        std::vector<BarLoop> loops = r.outer;
        loops.insert(loops.end(), r.openings[0].begin(), r.openings[0].end());
        const BarCheck b = checkBars(sk, std::vector<double>(sk.size(), spec->bar / 2), loops, 1e-6);
        if (!b.holds) std::printf("    %s: bars off by %g (narrowest %g of %g)\n", ex.c_str(), b.worst, b.narrowest, b.width);
        CHECK(b.holds && b.samples > 0);
        const BarCheck w = checkBars(sk, std::vector<double>(sk.size(), spec->bar * 0.6), loops, 1e-6);
        CHECK(!w.holds);
        const SymmetryCheck ds = checkSymmetry(*dg, de, 1e-6);
        std::printf("    %s: C%d (claimed %d), %d mirrors\n", ex.c_str(), ds.order, ds.claimed, ds.mirrors);
        CHECK(ds.holds);
        CHECK(ds.claimed <= 1 || ds.order % ds.claimed == 0);
    }
}

TEST(tracery_47f_spec_downstream)
{
    dn::Document doc;
    auto g = designGraph("circles6", "Six");
    CHECK(g.has_value());
    const DesignResult d = addDesign(doc, *g, "design", false);
    CHECK(d.ok);
    std::string why;
    dn::json::Value fs = dn::json::Value::object();
    fs.set("cell", dn::json::Value::string("Six"));
    fs.set("symmetry", dn::json::Value::string("wallpaper"));
    fs.set("group", dn::json::Value::string("p1"));
    fs.set("nx", dn::json::Value::number(2));
    fs.set("ny", dn::json::Value::number(2));
    patternCall(doc, "field", "Panel", fs, why);
    CHECK(why.empty());
    SolidSpec ss;
    ss.method = "steps";
    ss.steps = 2;
    const SolidApplied sa = applySolid(doc, "Solid1", "Panel", ss, "solid");
    CHECK(sa.ok);
    // the spec, read whole from the solid
    dn::json::Value sp = specJson(doc, "Solid1", why);
    CHECK(why.empty());
    CHECK(sp.get("graph") && sp.get("design") && sp.get("pattern") && sp.get("solid"));
    CHECK(sp.get("design") && sp.get("design")->str("motif") == "foils");
    auto recomputed = [](const dn::json::Value& r) {
        std::set<std::string> s;
        if (const dn::json::Value* a = r.get("recomputed"))
            for (const auto& x : a->items) s.insert(x.s);
        return s;
    };
    // the solid's height: only the solid
    dn::json::Value ch = dn::json::Value::object();
    dn::json::Value so = dn::json::Value::object();
    so.set("height", dn::json::Value::number(9));
    ch.set("solid", so);
    dn::json::Value r = setSpecCall(doc, "Solid1", ch, why);
    CHECK(why.empty());
    auto re = recomputed(r);
    if (re != std::set<std::string>{"solid:Solid1"})
        for (const auto& x : re) std::printf("    height recomputed %s\n", x.c_str());
    CHECK(re == std::set<std::string>{"solid:Solid1"});
    // the pattern's count: the pattern and the solid, not the cell
    ch = dn::json::Value::object();
    dn::json::Value fv = dn::json::Value::object();
    fv.set("nx", dn::json::Value::number(3));
    ch.set("field", fv);
    r = setSpecCall(doc, "Solid1", ch, why);
    CHECK(why.empty());
    re = recomputed(r);
    CHECK(re.count("pattern:Panel") && re.count("solid:Solid1") && !re.count("design:Six") && !re.count("graph:Six"));
    // the design's bar: the design's bars, the pattern, the solid (the centre lines stay)
    ch = dn::json::Value::object();
    dn::json::Value dv = dn::json::Value::object();
    dv.set("bar", dn::json::Value::number(5));
    ch.set("design", dv);
    r = setSpecCall(doc, "Solid1", ch, why);
    CHECK(why.empty());
    re = recomputed(r);
    CHECK(re.count("design:Six") && re.count("pattern:Panel") && re.count("solid:Solid1") && !re.count("graph:Six"));
    // a structure change (count 6 -> 5): the graph too
    ch = dn::json::Value::object();
    dv = dn::json::Value::object();
    dv.set("count", dn::json::Value::number(5));
    ch.set("design", dv);
    r = setSpecCall(doc, "Six", ch, why);
    CHECK(why.empty());
    re = recomputed(r);
    CHECK(re.count("graph:Six") && re.count("design:Six") && re.count("solid:Solid1"));
    // bad words and stages say so, nothing changes
    ch = dn::json::Value::object();
    dv = dn::json::Value::object();
    dv.set("motif", dn::json::Value::string("nonesuch"));
    ch.set("design", dv);
    why.clear();
    setSpecCall(doc, "Six", ch, why);
    CHECK(!why.empty());
    // relations of the whole chain
    why.clear();
    const dn::json::Value rel = relationsCall(doc, "Solid1", 0, why);
    CHECK(why.empty() && rel.get("tangency") && rel.get("symmetry") && rel.get("bars"));
    if (rel.get("summary")) std::printf("    relations: %s\n", rel.get("summary")->s.c_str());
    CHECK(rel.flag("holds"));
    // undo takes the last change back (one step)
    doc.undo();
    auto back = specOf(*loadGraph(doc, "Six"));
    CHECK(back && back->count == 6);
    // the plate of the solid: its stages end with the pattern and the solid
    const auto src = plateSource(doc, "Solid1", why);
    CHECK(src.has_value());
    if (src) {
        const auto st = plateStages(*src);
        CHECK(st.size() > 3 && st[st.size() - 1].kind == "solid" && st[st.size() - 2].kind == "pattern" && st[st.size() - 3].kind == "bars");
        writeFile("47f_doc_solid.svg", plateSvg(*src));
        dn::json::Value po = dn::json::Value::object();
        po.set("frames", dn::json::Value::boolean(true));
        const dn::json::Value pc = plateCall(doc, "Solid1", po, why);
        CHECK(pc.get("frames") && pc.get("frames")->items.size() == st.size());
    }
}

TEST(tracery_47f_nodes)
{
    using namespace dn::nodes;
    using NV = dn::nodes::Value;
    const auto& w = kindlib::traceryWords();
    auto has = [&](const std::string& s) { return std::find(w.begin(), w.end(), s) != w.end(); };
    const char* keys[] = {"tracery.circleDivide", "tracery.foilRing", "tracery.tangentCircle", "tracery.arcChain", "tracery.mouchette", "tracery.barOffset",
                          "tracery.cusp",         "tracery.subdivide", "tracery.cut",          "tracery.map",      "tracery.solid",     "tracery.check"};
    for (const char* key : keys) {
        const NodeKind* k = findKind(key);
        CHECK(k != nullptr);
        if (!k) continue;
        bool ok = has(k->name) && has(k->category) && !kindDescription(k->key).empty();
        for (const Port& p : k->inputs) ok = ok && has(p.name);
        for (const Port& p : k->outputs) ok = ok && has(p.name);
        if (!ok) std::printf("    %s: a word not in traceryWords()\n", key);
        CHECK(ok);
    }
    dn::nodes::Graph g;
    const NodeId div = g.add("tracery.circleDivide");
    const NodeId foil = g.add("tracery.foilRing");
    const NodeId bars = g.add("tracery.barOffset");
    const NodeId cusp = g.add("tracery.cusp");
    const NodeId fill = g.add("tracery.subdivide");
    const NodeId mou = g.add("tracery.mouchette");
    const NodeId tan = g.add("tracery.tangentCircle");
    const NodeId chain = g.add("tracery.arcChain");
    const NodeId cut = g.add("tracery.cut");
    const NodeId solid = g.add("tracery.solid");
    const NodeId check = g.add("tracery.check");
    const NodeId map = g.add("tracery.map");
    g.connect(foil, "Curves", bars, "Curves");
    g.connect(foil, "Curves", cut, "Curves");
    g.connect(foil, "Curves", solid, "Curves");
    g.connect(foil, "Curves", check, "Curves");
    g.connect(bars, "Bars", map, "Geometry");
    g.setValue(foil, "Cusps", {NV::boolean(true)});
    g.setValue(check, "Use", {NV::text("panel")});
    g.setValue(cusp, "Circle", {NV::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, 80)))});
    g.setValue(cut, "Boundary", {NV::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, 70)))});
    // tangent circle: two circles of 100 side by side on a line: the one in the gap between them and the line is R/4
    g.setValue(tan, "A", {NV::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, ON_3dPoint(0, 0, 0), 100)))});
    g.setValue(tan, "B", {NV::geometry(std::make_shared<ON_ArcCurve>(ON_Circle(ON_xy_plane, ON_3dPoint(200, 0, 0), 100)))});
    g.setValue(tan, "C", {NV::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(-300, -100, 0), ON_3dPoint(500, -100, 0)))});
    g.setValue(tan, "Rules", {NV::text("out:A out:B small")});
    g.setValue(tan, "Near", {NV::point(ON_3dPoint(100, -80, 0))});
    g.setValue(chain, "Ends", {NV::point(ON_3dPoint(100, 0, 0)), NV::point(ON_3dPoint(200, 50, 0))});
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 60), 80);
    std::shared_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, false, false));
    g.setValue(map, "Surface", {NV::geometry(cb)});
    g.setValue(map, "Mode", {NV::text("ring")});
    Evaluator ev(g);
    EvalContext ctx;
    dn::Document model;
    ctx.model = &model;
    ev.runAll(ctx);
    for (NodeId n : {div, foil, bars, cusp, fill, mou, tan, chain, cut, solid, check, map}) {
        const NodeState* s = g.state(n);
        if (s && !s->error.empty()) std::printf("    node %s: %s\n", g.node(n)->kind.c_str(), s->error.c_str());
        CHECK(s && s->error.empty());
    }
    auto outs = [&](NodeId n, size_t i) { return g.state(n) && g.state(n)->outputs.size() > i ? g.state(n)->outputs[i].size() : size_t(0); };
    CHECK(outs(div, 1) == 6);
    CHECK(outs(foil, 0) >= 4 && outs(foil, 2) == 1);
    CHECK(outs(bars, 0) == 1 && outs(bars, 2) >= 1);
    CHECK(outs(cusp, 1) == 4);
    CHECK(outs(chain, 0) == 2);
    CHECK(outs(cut, 0) == 1);
    CHECK(outs(solid, 0) == 1);
    CHECK(outs(map, 0) == 1);
    if (const NodeState* s = g.state(tan); s && s->outputs.size() > 2 && !s->outputs[2].empty()) {
        const double r = *s->outputs[2][0].asNumber();
        if (std::fabs(r - 25) > 1e-6) std::printf("    tangent circle radius %g\n", r);
        CHECK(std::fabs(r - 25) < 1e-6);
    }
    if (const NodeState* s = g.state(solid); s && s->outputs.size() > 2 && !s->outputs[1].empty()) CHECK(*s->outputs[1][0].asNumber() > 0);
    // the steps text reads back as the same graph
    if (const NodeState* s = g.state(foil); s && s->outputs.size() > 3 && !s->outputs[3].empty()) {
        auto back = fromText(*s->outputs[3][0].asText(), "Back");
        CHECK(back && evaluate(*back).ok());
    }
}

TEST(tracery_47f_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.holdOptions({{"Example", "Window"}});
    CHECK(run.start("Tracery"));
    run.typed("0,0,0");
    CHECK(designNames(doc).size() == 1);
    const std::string path = (outDir().empty() ? std::string("/tmp") : outDir()) + "/47f_command_plate.svg";
    std::remove(path.c_str());
    said.clear();
    run.holdOptions({{"Stage", "4"}, {"File", path}, {"Letters", "No"}});
    CHECK(run.start("TraceryDrawing"));
    CHECK(!run.active());
    std::ifstream f(path);
    CHECK(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    CHECK(ss.str().find("Step 5 of") != std::string::npos || ss.str().find("Given") != std::string::npos);
    CHECK(said.find("stages") != std::string::npos);
    // a stage past the end says so
    said.clear();
    run.holdOptions({{"Stage", "999"}});
    CHECK(run.start("TraceryDrawing"));
    CHECK(said.find("stages 0 to") != std::string::npos);
    dn::Input esc;
    esc.kind = dn::Input::Kind::Escape;
    run.input(esc);
    CHECK(!run.active());
    // nothing changed in the document (reads only)
    CHECK(!doc.canUndo() || doc.undoName() != "TraceryDrawing");
}
