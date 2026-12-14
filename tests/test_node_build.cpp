// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34E (docs/commands/ai_freeform.md): a node graph set up in one request (core/nodes/GraphBuild.h), parameters by
// name, the templates, measuring what a change did (core/nodes/GraphMeasure.h), bakes tied to the graph, and 33E's
// node gaps: History Record=Yes typed as one line, Loft's history values, Region Slits with an Up per pair.
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Measure.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/GraphBuild.h"
#include "core/nodes/GraphMeasure.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"

using namespace dn::nodes;
namespace json = dn::json;

namespace {

json::Value parsed(const std::string& text)
{
    std::string why;
    const auto v = json::parse(text, &why);
    if (!v) std::printf("  bad JSON in the test: %s\n", why.c_str());
    return v ? *v : json::Value();
}

void compute(Graph& g, dn::Document& model)
{
    Evaluator ev(g);
    EvalContext ctx;
    ctx.model = &model;
    ev.runAll(ctx);
}

bool clean(const Graph& g, const std::string& what)
{
    bool ok = true;
    for (const Node& n : g.nodes())
        if (const NodeState* s = g.state(n.id); s && !s->error.empty()) {
            std::printf("  %s: node %llu (%s, %s): %s\n", what.c_str(), (unsigned long long)n.id, n.kind.c_str(), n.prop("name").c_str(), s->error.c_str());
            ok = false;
        }
    return ok;
}

size_t outputSize(const Graph& g, NodeId id, const std::string& out)
{
    const NodeKind* k = g.kindOf(id);
    const NodeState* s = g.state(id);
    const int o = k ? k->outputIndex(out) : -1;
    return s && o >= 0 && size_t(o) < s->outputs.size() ? s->outputs[size_t(o)].size() : 0;
}

NodeId named(const BuildResult& r, const std::string& name)
{
    for (const auto& [n, id] : r.names)
        if (n == name) return id;
    return 0;
}

}  // namespace

// One request builds an 8 x 6 grid of boxes: names, links with a modifier in the same step, one computing.
TEST(node_build_1_graph_in_one_request)
{
    dn::Document model;
    Graph g;
    const BuildResult r = buildGraph(g, parsed(R"({
        "nodes": [
          {"name": "sx", "kind": "list.series", "set": {"Start": 500, "Step": 1000, "Count": 8}},
          {"name": "sz", "kind": "list.series", "set": {"Start": 500, "Step": 1000, "Count": 6}},
          {"name": "pt", "kind": "point"},
          {"name": "box", "kind": "sf.center_box", "set": {"X": 400, "Y": 50, "Z": 400}, "watch": "Box"}
        ],
        "links": ["sx.Series -> pt.X", "sz.Series -> pt.Z [graft]", {"from": "pt", "out": "Point", "to": "box", "in": "Base"}]
    })"));
    if (!r.ok) std::printf("  %s\n", r.error.c_str());
    CHECK(r.ok);
    CHECK(r.added.size() == 4 && r.links == 3);
    const NodeId pt = named(r, "pt"), box = named(r, "box");
    CHECK(pt && box);
    CHECK(g.modifiers(pt, false, "Z") != 0);  // the graft set with the link (33E: connect with mods)
    CHECK(findNamedNode(g, "BOX") == box);  // names are kept on the nodes, any case
    compute(g, model);
    CHECK(clean(g, "grid"));
    CHECK(outputSize(g, box, "Box") == 48);
    // The new nodes are laid out in columns, not on top of one another.
    CHECK(g.node(box)->x > g.node(pt)->x && g.node(pt)->x > g.node(named(r, "sx"))->x);

    // A second request changes nodes by name (no kind) and measures: 8 -> 10 columns.
    const auto before = measureWatched(g);
    CHECK(before.size() == 1 && before[0].count == 48 && std::abs(before[0].hi - 800) < 1e-6);
    const BuildResult r2 = buildGraph(g, parsed(R"({"nodes": [{"name": "sx", "set": {"Count": 10}}, {"name": "box", "set": {"X": 300, "Z": 300}}]})"));
    CHECK(r2.ok && r2.edited.size() == 2 && r2.added.empty());
    compute(g, model);
    const auto after = measureWatched(g);
    const auto lines = changeLines(before, after);
    CHECK(lines.size() == 1);
    if (!lines.empty()) std::printf("  change: %s\n", lines[0].c_str());
    CHECK(!lines.empty() && lines[0].find("box.Box: 48 -> 60 items") == 0);
    CHECK(!lines.empty() && lines[0].find("largest side 800 -> 600") != std::string::npos);
}

// A wrong entry says which one and why; the window tries the request on a copy, so nothing changes.
TEST(node_build_2_mistakes_named)
{
    Graph g;
    auto err = [&](const std::string& text) {
        Graph trial = g;
        const BuildResult r = buildGraph(trial, parsed(text));
        return r.ok ? std::string() : r.error;
    };
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "no.such"}]})").find("no node kind") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "point", "set": {"W": 1}}]})").find("has no input \"W\" (its inputs: X, Y, Z)") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "point"}], "links": ["a.Pt -> a.X"]})").find("has no output \"Pt\"") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "point"}], "links": ["a.Point -> b.X"]})").find("no node \"b\"") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "point"}, {"name": "a", "kind": "point"}]})").find("given twice") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "s", "kind": "list.series"}, {"name": "p", "kind": "point"}], "links": ["s.Series -> p.X [twist]"]})")
              .find("no modifier \"twist\"") != std::string::npos);
    CHECK(err(R"({"nodes": [], "bake": true})").find("unknown key \"bake\"") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "p", "kind": "point", "set": {"X": "abc"}}]})").find("p.X") != std::string::npos);
    CHECK(g.nodes().empty());
    // A name already in the graph is not added twice; leaving out kind changes it.
    CHECK(buildGraph(g, parsed(R"({"nodes": [{"name": "a", "kind": "point"}]})")).ok);
    CHECK(err(R"({"nodes": [{"name": "a", "kind": "point"}]})").find("already has a node named \"a\"") != std::string::npos);
    CHECK(err(R"({"nodes": [{"name": "a", "set": {"X": [1, 2, 3]}}]})").empty());
    // The window refuses some kinds (script nodes, file commands) through BuildOptions.
    BuildOptions o;
    o.allowKind = [](const NodeKind& k) { return k.key == "expression" ? std::string("not here") : std::string(); };
    Graph t = g;
    const BuildResult r = buildGraph(t, parsed(R"({"nodes": [{"name": "e", "kind": "expression"}]})"), o);
    CHECK(!r.ok && r.error.find("not here") != std::string::npos);
}

// op=params: named sliders set; a value outside the range widens it (said); an unknown name lists the names there are.
TEST(node_build_3_params)
{
    dn::Document model;
    Graph g;
    CHECK(buildGraph(g, parsed(R"({"nodes": [{"name": "count", "kind": "slider", "set": {"Min": 1, "Max": 10, "Value": 4}},
                                              {"name": "s", "kind": "list.series", "watch": true}],
                                   "links": ["count.Value -> s.Count"]})")).ok);
    compute(g, model);
    CHECK(outputSize(g, findNamedNode(g, "s"), "Series") == 4);
    const auto before = measureWatched(g);
    BuildResult p = setParams(g, parsed(R"({"count": 14})"));
    CHECK(p.ok && p.notes.size() == 1 && p.notes[0].find("Max raised from 10 to 14") != std::string::npos);
    compute(g, model);
    CHECK(outputSize(g, findNamedNode(g, "s"), "Series") == 14);
    const auto lines = changeLines(before, measureWatched(g));
    CHECK(!lines.empty() && lines[0].find("4 -> 14 items") != std::string::npos);
    p = setParams(g, parsed(R"({"cnt": 2})"));
    CHECK(!p.ok && p.error.find("no parameter \"cnt\"") != std::string::npos && p.error.find("count") != std::string::npos);
}

// Every template builds, computes without an error, and reports its watched outputs; parameters change it.
TEST(node_build_4_templates)
{
    CHECK(graphTemplates().size() >= 3);
    for (const GraphTemplate& t : graphTemplates()) {
        dn::Document model;
        Graph g;
        std::string why;
        const auto req = templateRequest(t, nullptr, &why);
        CHECK(req.has_value());
        if (!req) continue;
        const BuildResult r = buildGraph(g, *req);
        if (!r.ok) std::printf("  template %s: %s\n", t.name.c_str(), r.error.c_str());
        CHECK(r.ok);
        compute(g, model);
        CHECK(clean(g, t.name));
        const auto m = measureWatched(g);
        CHECK(m.size() == t.watch.size());
        for (const auto& x : m) {
            std::printf("  %s: %s\n", t.name.c_str(), measureText(x).c_str());
            CHECK(x.computed && x.error.empty() && x.count > 0);
        }
        CHECK(findNamedNode(g, t.bake) != 0);
        CHECK(!t.what.empty() && !t.tryChange.empty());
        // Each parameter is a named slider.
        for (const auto& p : t.params) CHECK(findNamedNode(g, p.name) != 0 && g.node(findNamedNode(g, p.name))->kind == "slider");
        // An unknown parameter is refused.
        const json::Value bad = parsed(R"({"nope": 1})");
        CHECK(!templateRequest(t, &bad, &why) && why.find("no parameter \"nope\"") != std::string::npos);
    }
}

// Acceptance row 7: the attractor-line facade, one parameter changed: the panels follow, the change is reported.
TEST(node_build_5_attractor_facade_change)
{
    dn::Document model;
    Graph g;
    const GraphTemplate* t = findGraphTemplate("attractor_facade");
    CHECK(t != nullptr);
    if (!t) return;
    const json::Value params = parsed(R"({"columns": 12, "rows": 8})");
    std::string why;
    CHECK(buildGraph(g, *templateRequest(*t, &params, &why)).ok);
    compute(g, model);
    CHECK(clean(g, "facade"));
    const NodeId panels = findNamedNode(g, "panels");
    CHECK(outputSize(g, panels, "Box") == 96);
    const auto before = measureWatched(g);
    CHECK(before.size() == 1 && before[0].hi <= 1400 + 1e-6 && before[0].lo >= 300 - 1e-6 && before[0].hi > before[0].lo * 2);
    // Max size 1400 -> 900: the largest panels shrink, the count stays.
    CHECK(setParams(g, parsed(R"({"max_size": 900})")).ok);
    compute(g, model);
    const auto after = measureWatched(g);
    CHECK(after[0].count == 96 && after[0].hi <= 900 + 1e-6 && after[0].hi < before[0].hi - 100);
    const auto lines = changeLines(before, after);
    std::printf("  max_size 1400 -> 900: %s\n", lines[0].c_str());
    CHECK(lines[0].find("96 items (same count)") != std::string::npos && lines[0].find("largest side") != std::string::npos &&
          lines[0].find(" -> ") != std::string::npos);
    // Columns 12 -> 16: 128 panels; the extent grows along X.
    CHECK(setParams(g, parsed(R"({"columns": 16})")).ok);
    compute(g, model);
    const auto wider = measureWatched(g);
    CHECK(wider[0].count == 128 && wider[0].box.Diagonal().x > after[0].box.Diagonal().x + 5000);
    CHECK(changeLines(after, wider)[0].find("96 -> 128 items") != std::string::npos);
}

// Bakes tied to the graph: the second bake of the same nodes replaces the first in one undo step (replace), or says
// the first is still there.
TEST(node_build_6_bake_replaces_earlier)
{
    dn::Document model;
    Graph g;
    CHECK(buildGraph(g, parsed(R"({"nodes": [{"name": "n", "kind": "slider", "set": {"Min": 1, "Max": 20, "Value": 10}, "preview": false},
                                              {"name": "s", "kind": "list.series", "set": {"Step": 5}, "preview": false},
                                              {"name": "p", "kind": "point"},
                                              {"name": "b", "kind": "sf.center_box"}],
                                   "links": ["n.Value -> s.Count", "s.Series -> p.Z", "p.Point -> b.Base"]})")).ok);
    compute(g, model);
    const NodeId b = findNamedNode(g, "b");
    LinkedBake first = bakeLinked(g, {b}, model, {}, false);
    CHECK(first.ids.size() == 10 && first.version == 1 && first.earlier.empty());
    const dn::Object* o = model.find(first.ids[0]);
    bool tagged = false;
    for (const auto& [k, v] : o->userStrings) tagged = tagged || (k == kBakeKey && v.find("nodes=" + std::to_string(b) + ";out=;bake=1;graph=") == 0);
    CHECK(tagged);
    CHECK(setParams(g, parsed(R"({"n": 14})")).ok);
    compute(g, model);
    // Without replace: the first bake stays and is named.
    LinkedBake second = bakeLinked(g, {b}, model, {}, false);
    CHECK(second.ids.size() == 14 && second.version == 2 && second.earlier.size() == 10 && second.earlierVersion == 1);
    CHECK(model.objects().size() == 24);
    CHECK(model.undo());
    CHECK(model.objects().size() == 10);
    // With replace: one undo step takes out the 10 and adds the 14.
    LinkedBake third = bakeLinked(g, {b}, model, {}, true);
    CHECK(third.ids.size() == 14 && third.replaced.size() == 10 && third.version == 2);
    CHECK(model.objects().size() == 14);
    for (dn::ObjectId id : first.ids) CHECK(model.find(id) == nullptr);
    CHECK(model.undo());
    CHECK(model.objects().size() == 10);
    // An output of its own is a bake of its own (Box only vs everything).
    LinkedBake boxOnly = bakeLinked(g, {b}, model, "Box", true);
    CHECK(boxOnly.version == 1 && boxOnly.replaced.empty() && model.objects().size() == 24);
}

// 33E gap 13: "History Record=Yes" typed as one line ends the command (it waited for Enter and ate the next line).
TEST(node_build_7_history_one_line)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    dn::historySettings() = dn::HistorySettings{};
    run.holdOptions({{"Record", "Yes"}});
    run.start("History");
    CHECK(!run.active());
    CHECK(dn::historySettings().record);
    // Typed with the value after the name in the old way it still works too.
    dn::historySettings() = dn::HistorySettings{};
    run.start("History", "Record=Yes Update=No");
    CHECK(!run.active() && dn::historySettings().record && !dn::historySettings().update);
    // Without options it still asks.
    run.start("History");
    CHECK(run.active());
    run.input(dn::Input::escape());
    dn::historySettings() = dn::HistorySettings{};
}

// 33E gap 13: Loft's history has values to change: each section's scale and twist about its centre.
TEST(node_build_8_loft_history_values)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    auto circle = [&](double z, double r) {
        ON_NurbsCurve nc;
        ON_Circle(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis), r).GetNurbForm(nc);
        return doc.add(nc);
    };
    const dn::ObjectId a = circle(0, 10), b = circle(20, 10), c = circle(40, 10);
    dn::historySettings() = dn::HistorySettings{};
    dn::historySettings().record = true;
    doc.setSelection({a, b, c});
    run.typed("Loft");
    run.input(dn::Input::enter());
    dn::ObjectId srf = 0;
    for (const auto& o : doc.objects()) srf = std::max(srf, o.id);
    CHECK(srf > c);
    const dn::HistoryRecord* h = dn::historyOf(*doc.find(srf));
    CHECK(h && h->values.count("scale2") && h->values.count("twist0"));
    const ON_BoundingBox wide = doc.find(srf)->geometry->BoundingBox();
    std::string why;
    CHECK(dn::setHistoryValue(doc, srf, "scale1", 0.5, &why) == 1);
    const ON_BoundingBox narrow = doc.find(srf)->geometry->BoundingBox();
    // The middle section halved: the surface is narrower there (its box no wider), the ends as they were.
    CHECK(narrow.Diagonal().x <= wide.Diagonal().x + 1e-6 && std::abs(narrow.Diagonal().z - 40) < 1e-6);
    const ON_Brep* br = ON_Brep::Cast(doc.find(srf)->geometry.get());
    CHECK(br != nullptr);
    if (br) {
        ON_3dPoint mid;
        double best = 1e300;
        for (int i = 0; i <= 40; ++i) {  // the point of the surface nearest the axis at z 20
            const ON_Surface* s = br->m_F[0].SurfaceOf();
            const ON_Interval u = s->Domain(0), v = s->Domain(1);
            for (int j = 0; j <= 40; ++j) {
                const ON_3dPoint q = s->PointAt(u.ParameterAt(i / 40.0), v.ParameterAt(j / 40.0));
                if (std::abs(q.z - 20) < 0.6) best = std::min(best, std::hypot(q.x, q.y));
            }
        }
        std::printf("  radius at z 20 after scale1 0.5: %.3f\n", best);
        CHECK(best < 6.0 && best > 4.0);
    }
    // The sections are not changed, and twist is taken too.
    CHECK(std::abs(doc.find(b)->geometry->BoundingBox().Diagonal().x - 20) < 1e-6);
    CHECK(dn::setHistoryValue(doc, srf, "twist2", 30, &why) == 1);
    CHECK(dn::setHistoryValue(doc, srf, "scale0", -1, &why) == 0 && why.find("more than 0") != std::string::npos);
    dn::historySettings() = dn::HistorySettings{};
}

// The node gap from the tutorial comparison (8-7): Region Slits with one Up per crossing pair.
TEST(node_build_9_region_slits_up_per_pair)
{
    dn::Document model;
    // A horizontal ring (a rectangle in the XY plane) and two upright ribs crossing it, one in XZ and one in YZ:
    // each pair meets along a horizontal line, square to the default Up (0,0,1).
    auto build = [&](const std::string& ups, Graph& g) {
        return buildGraph(g, parsed(R"({"nodes": [
            {"name": "ring", "kind": "curve.rect", "set": {"X Size": "40", "Y Size": "40"}},
            {"name": "px", "kind": "plane", "set": {"X Axis": "1,0,0", "Y Axis": "0,0,1"}},
            {"name": "py", "kind": "plane", "set": {"X Axis": "0,1,0", "Y Axis": "0,0,1"}},
            {"name": "ribx", "kind": "curve.rect", "set": {"X Size": "60", "Y Size": "10"}},
            {"name": "riby", "kind": "curve.rect", "set": {"X Size": "60", "Y Size": "10"}},
            {"name": "m", "kind": "tree.merge"},
            {"name": "rs", "kind": "x.region_slits", "set": {"Width": "1")" + ups + R"(}}],
            "links": ["px.Plane -> ribx.Plane", "py.Plane -> riby.Plane",
                      "ring.Rectangle -> rs.Regions", "ribx.Rectangle -> m.A", "riby.Rectangle -> m.B", "m.Tree -> rs.Others"]})"));
    };
    Graph g0;
    BuildResult r0 = build("", g0);
    if (!r0.ok) std::printf("  %s\n", r0.error.c_str());
    CHECK(r0.ok);
    compute(g0, model);
    CHECK(clean(g0, "slits"));
    const NodeState* s0 = g0.state(findNamedNode(g0, "rs"));
    bool warned = false;
    for (const auto& w : s0->warnings) warned = warned || w.find("square to their Up") != std::string::npos;
    CHECK(warned);
    // One Up per pair: +X for the ring and the XZ rib, +Y for the ring and the YZ rib: no guess. The ring (Regions) is
    // slotted from its lower end along Up, so with +X, +Y it loses area on its -x and -y sides (its centre moves to +x,
    // +y); flipping both Ups moves it the other way.
    auto centroidOfRing = [&](Graph& g) {
        const NodeState* s = g.state(findNamedNode(g, "rs"));
        const ON_Curve* c = s && !s->outputs[0].empty() ? ON_Curve::Cast(kindlib::geometryOf(s->outputs[0][0])) : nullptr;
        dn::MassProperties mp;
        if (c) dn::curveAreaProperties(*c, 1e-6, mp);
        return mp.centroid();
    };
    Graph g1, g2;
    CHECK(build(R"(, "Up": ["1,0,0", "0,1,0"])", g1).ok);
    CHECK(build(R"(, "Up": ["-1,0,0", "0,-1,0"])", g2).ok);
    compute(g1, model);
    compute(g2, model);
    CHECK(clean(g1, "slits up") && clean(g2, "slits down"));
    for (const auto& w : g1.state(findNamedNode(g1, "rs"))->warnings) CHECK(w.find("square to their Up") == std::string::npos);
    const ON_3dPoint c1 = centroidOfRing(g1), c2 = centroidOfRing(g2);
    std::printf("  ring centroid: up +x,+y %.3f,%.3f; -x,-y %.3f,%.3f\n", c1.x, c1.y, c2.x, c2.y);
    CHECK(c1.x > 0.01 && c1.y > 0.01 && c2.x < -0.01 && c2.y < -0.01);
}
