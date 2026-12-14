// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Node-based parametric modelling, the core (docs/commands/nodes.md, section 5).
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/Bake.h"
#include "core/nodes/CommandNodes.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Expression.h"
#include "core/nodes/Json.h"
#include "core/nodes/NodeFile.h"
#include "testing.h"

using namespace dn::nodes;

namespace {

// The registry's command nodes, registered once for these tests.
void ensureCommands()
{
    static const bool done = [] {
        std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
        std::stringstream s;
        s << f.rdbuf();
        return registerCommandNodes(readRegistry(s.str())) > 100;
    }();
    CHECK(done);
}

struct Session {
    dn::Document model;
    Graph g;
    Evaluator ev{g};
    EvalContext ctx;
    Session() { ctx.model = &model; }
    void run() { ev.runAll(ctx); }
    const Data& out(NodeId id, size_t o = 0)
    {
        static const Data none;
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o] : none;
    }
    double num(NodeId id, size_t i = 0)
    {
        const Data& d = out(id);
        return i < d.size() && d[i].asNumber() ? *d[i].asNumber() : NAN;
    }
};

Data N(double v) { return {Value::number(v)}; }

const ON_Brep* brepOf(const Value& v)
{
    const auto* g = v.asGeometry();
    if (!g || !*g) return nullptr;
    if (const auto* b = ON_Brep::Cast(g->get())) return b;
    return nullptr;
}

bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e; }

}  // namespace

TEST(nodes_1_json_round_trip)
{
    const std::string text = R"({"a": [1, 2.5, -3e2], "b": {"c": "x\"yé😀", "d": true, "e": null}})";
    const auto v = dn::json::parse(text);
    CHECK(v && v->get("a") && v->get("a")->items.size() == 3 && v->get("a")->items[2].n == -300);
    CHECK(v && v->get("b")->str("c") == "x\"y\xc3\xa9\xf0\x9f\x98\x80");
    const auto back = dn::json::parse(dn::json::write(*v, 2));
    CHECK(back && dn::json::write(*back) == dn::json::write(*v));
    std::string why;
    CHECK(!dn::json::parse("{\"a\": }", &why) && !why.empty());
    CHECK(!dn::json::parse("[1, 2] x"));
}

TEST(nodes_2_expression)
{
    const std::map<std::string, double> vars = {{"x", 2}, {"y", 3}};
    CHECK(near(*evaluateExpression("x*2+1", vars), 5));
    CHECK(near(*evaluateExpression("2^3^2", {}), 512));
    CHECK(near(*evaluateExpression("-x^2", vars), -4));
    CHECK(near(*evaluateExpression("(x+y)*2 % 4", vars), 2));
    CHECK(near(*evaluateExpression("sin(pi/2) + max(1, y, 2) + atan2(0, 1)", vars), 4));
    CHECK(near(*evaluateExpression("if(x > y, 10, 20)", vars), 20));
    CHECK(near(*evaluateExpression("x >= 2 and not y < 3", vars), 1));
    CHECK(near(*evaluateExpression("deg(rad(90))", {}), 90));
    std::string why;
    CHECK(!evaluateExpression("x +", vars, &why) && !why.empty());
    CHECK(!evaluateExpression("q + 1", vars, &why) && why.find("q") != std::string::npos);
    CHECK(!evaluateExpression("sin(1, 2)", vars, &why));
}

TEST(nodes_3_conversions)
{
    CHECK(*convert(Value::text("2.5"), Type::Number)->asNumber() == 2.5);
    CHECK(*convert(Value::number(2.6), Type::Integer)->asInteger() == 3);
    CHECK(*convert(Value::text("yes"), Type::Boolean)->asBoolean());
    CHECK(*convert(Value::text("1,2,3"), Type::Point)->asPoint() == ON_3dPoint(1, 2, 3));
    CHECK(*convert(Value::point(ON_3dPoint(1, 2, 3)), Type::Vector)->asVector() == ON_3dVector(1, 2, 3));
    CHECK(!convert(Value::text("abc"), Type::Point));
    CHECK(!convert(Value::text("abc"), Type::Number));
    CHECK(toText(Value::point(ON_3dPoint(1, -0.5, 0))) == "1,-0.5,0");
    CHECK(toText(Value::boolean(true)) == "Yes");
    const auto g = convert(Value::point(ON_3dPoint(1, 1, 1)), Type::Geometry);
    CHECK(g && g->asGeometry() && ON_Point::Cast(g->asGeometry()->get()));
}

TEST(nodes_4_links_and_cycles)
{
    Graph g;
    const NodeId a = g.add("number"), b = g.add("expression"), c = g.add("expression");
    CHECK(a && b && c && !g.add("no such kind"));
    CHECK(g.connect(a, "Value", b, "x"));
    CHECK(g.connect(b, "Result", c, "x"));
    std::string why;
    CHECK(!g.connect(c, "Result", b, "y", &why) && !why.empty());  // a loop
    CHECK(!g.connect(b, "Result", b, "y"));
    CHECK(!g.connect(a, "Nope", c, "y"));
    // An input takes one link: a new one replaces the old.
    const NodeId d = g.add("number");
    CHECK(g.connect(d, "Value", b, "x") && g.links().size() == 2 && g.linkInto(b, "x")->from == d);
    CHECK(g.order().size() == 4);
    const auto down = g.downstream(d);
    CHECK(down.count(b) && down.count(c) && !down.count(a));
    CHECK(g.remove(b) && g.links().empty());
    CHECK(g.addGroup("G", {a, c}) && g.groups().size() == 1);
    CHECK(g.remove(a) && g.remove(c) && g.groups().empty());  // an empty group goes too
}

TEST(nodes_5_only_downstream_recomputes)
{
    Session s;
    const NodeId slider = s.g.add("slider"), other = s.g.add("number");
    const NodeId twice = s.g.add("expression"), sum = s.g.add("expression");
    s.g.setValue(twice, "Expression", {Value::text("x*2")});
    s.g.setValue(sum, "Expression", {Value::text("x+y")});
    s.g.connect(slider, "Value", twice, "x");
    s.g.connect(twice, "Result", sum, "x");
    s.g.connect(other, "Value", sum, "y");
    s.g.setValue(other, "Value", N(100));
    s.run();
    CHECK(near(s.num(sum), 110));  // slider default 5
    const unsigned otherRev = s.g.state(other)->revision, sumRev = s.g.state(sum)->revision;
    s.g.setValue(slider, "Value", N(8));
    CHECK(s.g.state(slider)->dirty && s.g.state(twice)->dirty && s.g.state(sum)->dirty && !s.g.state(other)->dirty);
    s.run();
    CHECK(near(s.num(sum), 116));
    CHECK(s.g.state(other)->revision == otherRev && s.g.state(sum)->revision == sumRev + 1);
    // The slider keeps its value between Min and Max.
    s.g.setValue(slider, "Value", N(50));
    s.run();
    CHECK(near(s.num(slider), 10) && !s.g.state(slider)->warnings.empty());
}

TEST(nodes_6_longest_list)
{
    Session s;
    const NodeId series = s.g.add("list.series"), two = s.g.add("list"), e = s.g.add("expression");
    s.g.setValue(series, "Start", N(1));
    s.g.setValue(series, "Count", {Value::integer(3)});
    s.g.setValue(two, "A", {Value::number(10), Value::number(20)});
    s.g.setValue(e, "Expression", {Value::text("x*2+1+y")});
    s.g.connect(series, "Series", e, "x");
    s.run();
    CHECK(s.out(e).size() == 3 && near(s.num(e, 0), 3) && near(s.num(e, 1), 5) && near(s.num(e, 2), 7));  // card row 8
    s.g.connect(two, "List", e, "y");
    s.run();
    // x = 1 2 3, y = 10 20 (20 again): 13 25 27.
    CHECK(s.out(e).size() == 3 && near(s.num(e, 0), 13) && near(s.num(e, 1), 25) && near(s.num(e, 2), 27));
    // An empty input: no runs, a warning, no error.
    s.g.setValue(series, "Count", {Value::integer(0)});
    s.run();
    CHECK(s.out(e).empty() && s.g.state(e)->error.empty() && !s.g.state(e)->warnings.empty());
    // A value that cannot be converted: an error naming the input.
    const NodeId t = s.g.add("text");
    s.g.setValue(t, "Value", {Value::text("abc")});
    s.g.connect(t, "Value", e, "x");
    s.run();
    CHECK(s.g.state(e)->error.find("x") != std::string::npos);
}

TEST(nodes_7_list_nodes)
{
    Session s;
    const NodeId range = s.g.add("list.range"), item = s.g.add("list.item"), len = s.g.add("list.length");
    s.g.setValue(range, "End", N(10));
    s.g.connect(range, "Range", item, "List");
    s.g.connect(range, "Range", len, "List");
    s.g.setValue(item, "Index", {Value::integer(-1), Value::integer(1), Value::integer(7)});
    s.run();
    CHECK(s.out(range).size() == 5 && near(s.num(range, 4), 10) && near(s.num(range, 1), 2.5));
    CHECK(*s.out(len)[0].asInteger() == 5);
    CHECK(s.out(item).size() == 3 && near(s.num(item, 0), 10) && near(s.num(item, 1), 2.5) && near(s.num(item, 2), 5));
    CHECK(wrapIndex(-6, 5) == 4 && wrapIndex(5, 5) == 0);
    const NodeId pt = s.g.add("point"), pl = s.g.add("plane");
    s.g.setValue(pt, "X", {Value::number(1), Value::number(2)});
    s.g.connect(pt, "Point", pl, "Origin");
    s.run();
    CHECK(s.out(pl).size() == 2 && s.out(pl)[1].asPlane()->origin == ON_3dPoint(2, 0, 0));
    s.g.setValue(pl, "Y Axis", {Value::vector(ON_3dVector(2, 0, 0))});  // parallel to X
    s.run();
    CHECK(!s.g.state(pl)->error.empty());
}

TEST(nodes_8_catalog)
{
    std::ifstream f(std::string(DNURBS_SOURCE_DIR) + "/registry/commands.json");
    std::stringstream ss;
    ss << f.rdbuf();
    const auto reg = readRegistry(ss.str());
    CHECK(reg.size() > 1000);
    int in = 0, out = 0;
    std::map<std::string, CatalogEntry> by;
    for (const CatalogEntry& e : commandCatalog(reg)) {
        (e.included ? in : out)++;
        CHECK(e.included || !e.reason.empty());
        by[e.id] = e;
    }
    CHECK(by["curve.circle"].included && by["surface.extrude_crv"].included && by["solid.box"].included);
    CHECK(!by["view.zoom"].included && !by["tools.grasshopper"].included && !by["edit.undo"].included);
    CHECK(!by["sculpt.sculpt"].included);
    std::printf("  node catalog: %d commands are nodes, %d left out\n", in, out);
    // Every recipe is for a command the catalog takes.
    for (const CommandRecipe& r : commandRecipes()) {
        bool found = false;
        for (const auto& [id, e] : by) found = found || (e.name == r.command && e.included);
        CHECK(found);
    }
}

TEST(nodes_9_slider_circle_extrude)
{
    ensureCommands();
    Session s;
    const NodeId slider = s.g.add("slider"), circle = s.g.add("cmd:curve.circle"), dist = s.g.add("number");
    const NodeId extrude = s.g.add("cmd:surface.extrude_crv");
    CHECK(circle && extrude);
    s.g.setValue(dist, "Value", N(10));
    CHECK(s.g.connect(slider, "Value", circle, "Radius"));
    CHECK(s.g.connect(circle, "Result", extrude, "Curve"));
    CHECK(s.g.connect(dist, "Value", extrude, "Distance"));
    s.run();
    CHECK(s.g.state(extrude)->error.empty());
    CHECK(s.out(extrude).size() == 1);
    const ON_Brep* b = s.out(extrude).empty() ? nullptr : brepOf(s.out(extrude)[0]);
    CHECK(b && !b->IsSolid() && near(b->BoundingBox().m_max.z, 10) && near(b->BoundingBox().m_max.x, 5));
    CHECK(s.model.objects().empty());  // only a preview: the model is untouched (card row 1)
    // Card row 2: the slider moves; the number node is not run again.
    const unsigned distRev = s.g.state(dist)->revision;
    s.g.setValue(slider, "Value", N(8));
    const auto t0 = std::chrono::steady_clock::now();
    s.run();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  recompute after the slider moved (Circle + ExtrudeCrv): %.2f ms (circle %.2f, extrude %.2f)\n", ms,
                s.g.state(circle)->ms, s.g.state(extrude)->ms);
    b = s.out(extrude).empty() ? nullptr : brepOf(s.out(extrude)[0]);
    CHECK(b && near(b->BoundingBox().m_max.x, 8) && s.g.state(dist)->revision == distRev);
    // Card row 3: Solid on.
    s.g.setValue(extrude, "Solid", {Value::boolean(true)});
    s.run();
    b = s.out(extrude).empty() ? nullptr : brepOf(s.out(extrude)[0]);
    CHECK(b && b->IsSolid());
    // Card row 4: Bake, one undo step.
    const auto ids = bake(s.g, {extrude}, s.model);
    CHECK(ids.size() == 1 && s.model.objects().size() == 1 && s.model.selected().size() == 1);
    CHECK(s.model.undo() && s.model.objects().empty());
    // Everything previewed: the circle and the extrusion.
    CHECK(bake(s.g, {}, s.model).size() == 2);
}

TEST(nodes_10_recipes)
{
    ensureCommands();
    struct Case {
        const char* id;
        std::vector<std::pair<const char*, Data>> values;
        bool needsCurve, needsCurves, needsSolid;
        const char* kind;  // geometryKind of the first result
    };
    ON_3dPointArray pts;
    const std::vector<Case> cases = {
        {"curve.point", {}, false, false, false, "Point"},
        {"curve.line", {}, false, false, false, "Curve"},
        {"curve.circle", {}, false, false, false, "Curve"},
        {"curve.rectangle", {}, false, false, false, "Curve"},
        {"solid.sphere", {}, false, false, true, ""},
        {"solid.box", {}, false, false, true, "Polysurface"},
        {"solid.cylinder", {}, false, false, true, ""},
        {"surface.extrude_crv", {}, true, false, false, "Surface"},
        {"transform.move", {}, true, false, false, "Curve"},
        {"transform.rotate", {}, true, false, false, "Curve"},
        {"transform.scale", {}, true, false, false, "Curve"},
        {"curve.offset", {}, true, false, false, "Curve"},
        {"surface.loft", {}, false, true, false, "Surface"},
        {"subd.pipe", {}, true, false, true, ""},
    };
    for (const Case& c : cases) {
        Session s;
        const NodeKind* k = findKind(std::string("cmd:") + c.id);
        CHECK(k != nullptr);
        if (!k) {
            std::printf("  no node for %s\n", c.id);
            continue;
        }
        const NodeId n = s.g.add(k->key);
        if (c.needsCurve || c.needsCurves) {
            const NodeId src = s.g.add("list");
            Data curves;
            curves.push_back(Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0))));
            if (c.needsCurves)
                curves.push_back(Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 5, 3), ON_3dPoint(10, 5, 3))));
            s.g.setValue(src, "A", curves);
            CHECK(s.g.connect(src, "List", n, k->inputs[0].name));
        }
        s.run();
        const NodeState* st = s.g.state(n);
        const bool ok = st->error.empty() && !s.out(n).empty();
        CHECK(ok);
        if (!ok) {
            std::printf("  %s: %s\n", c.id, st->error.c_str());
            continue;
        }
        const auto* g = s.out(n)[0].asGeometry();
        CHECK(g && *g);
        if (!g || !*g) continue;
        if (*c.kind) {
            const bool same = geometryKind(**g) == c.kind;
            CHECK(same);
            if (!same) std::printf("  %s made a %s\n", c.id, geometryKind(**g).c_str());
        }
        if (c.needsSolid) {
            const ON_Brep* b = ON_Brep::Cast(g->get());
            const ON_Extrusion* e = ON_Extrusion::Cast(g->get());
            CHECK((b && b->IsSolid()) || (e && e->IsSolid()));
        }
    }
    // Move: the curve moved by the Motion vector.
    Session s;
    const NodeId src = s.g.add("list"), mv = s.g.add("cmd:transform.move");
    s.g.setValue(src, "A", {Value::geometry(std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)))});
    s.g.connect(src, "List", mv, "Geometry");
    s.g.setValue(mv, "Motion", {Value::vector(ON_3dVector(0, 0, 7))});
    s.run();
    const auto* g = s.out(mv).empty() ? nullptr : s.out(mv)[0].asGeometry();
    CHECK(g && near((*g)->BoundingBox().m_min.z, 7));
}

TEST(nodes_11_range_of_radii)
{
    ensureCommands();
    Session s;
    const NodeId range = s.g.add("list.range"), circle = s.g.add("cmd:curve.circle");
    s.g.setValue(range, "End", N(10));
    s.g.connect(range, "Range", circle, "Radius");
    s.run();
    // Card row 7: radius 0 fails as one item, the other four are made (N-B: an empty item keeps its place).
    const NodeState* st = s.g.state(circle);
    CHECK(st->error.empty() && st->runs == 5 && s.out(circle).size() == 5 && s.out(circle)[0].empty() && !st->warnings.empty());
}

TEST(nodes_12_generic_command_node)
{
    ensureCommands();
    Session s;
    const NodeKind* k = findKind("cmd:curve.polyline");
    CHECK(k && k->inputIndex("Steps") == 2 && k->inputIndex("A") == 3);
    const NodeId n = s.g.add("cmd:curve.polyline");
    s.g.setValue(n, "Steps", {Value::text("0,0,0\n10,0,0\n{A}\n")});
    s.g.setValue(n, "A", {Value::point(ON_3dPoint(10, 10, 0))});
    s.run();
    CHECK(s.g.state(n)->error.empty() && s.out(n).size() == 1);
    const auto* g = s.out(n).empty() ? nullptr : s.out(n)[0].asGeometry();
    CHECK(g && ON_Curve::Cast(g->get()) && near((*g)->BoundingBox().m_max.y, 10));
    // A command that keeps asking fails with its prompt.
    const NodeId stuck = s.g.add("cmd:curve.circle");
    s.g.setValue(stuck, "Center", {Value::text("not a point")});
    s.run();
    CHECK(!s.g.state(stuck)->error.empty());
    // Analysis commands give their reading in Message.
    const NodeId len = s.g.add("cmd:analyze.length");
    if (len) {
        s.g.connect(n, "Result", len, "Geometry");
        s.run();
        const Data& m = s.out(len, 1);
        CHECK(s.g.state(len)->error.empty() && !m.empty() && m[0].asText() && m[0].asText()->find("20") != std::string::npos);
    }
}

TEST(nodes_13_file_round_trip)
{
    Graph g;
    const NodeId a = g.add("slider", 10, 20), b = g.add("expression", 200, 20), p = g.add("plane");
    g.setValue(a, "Value", N(7.25));
    g.setValue(b, "Expression", {Value::text("x*\"2\"\n")});
    g.setValue(p, "Origin", {Value::point(ON_3dPoint(1, 2, 3))});
    g.setValue(p, "X Axis", {Value::vector(ON_3dVector(0, 1, 0))});
    g.setRefs(a, {"{11111111-2222-3333-4444-555555555555}"});
    g.setPreview(b, false);
    g.connect(a, "Value", b, "x");
    g.addGroup("Base", {a, b});
    const NodeId unknown = g.insert(Node{0, "from.a.later.version", 5, 5, {}, {}, true});
    CHECK(unknown != 0);
    const std::string text = writeGraph(g);
    CHECK(text.find("\"format\": \"dnurbs-nodes\"") != std::string::npos && text.find("\"version\": 3") != std::string::npos);
    Graph back;
    std::string why;
    CHECK(readGraph(text, back, &why));
    CHECK(writeGraph(back) == text);
    CHECK(back.node(b) && !back.node(b)->preview && back.groups().size() == 1 && back.groups()[0].name == "Base");
    CHECK(back.node(unknown) && back.node(unknown)->kind == "from.a.later.version");
    // Not ours, or too new.
    Graph none;
    CHECK(!readGraph("{\"format\": \"something\", \"version\": 1}", none, &why) && !why.empty());
    CHECK(!readGraph("{\"format\": \"dnurbs-nodes\", \"version\": 99}", none, &why) && why.find("99") != std::string::npos);
    CHECK(!readGraph("not json", none, &why));
    // An unknown kind fails when run, and says so.
    Session s;
    readGraph(text, s.g);
    s.run();
    CHECK(s.g.state(unknown)->error.find("from.a.later.version") != std::string::npos);

    // In the 3dm (card row 5), as the document user string DNURBS.NodeGraph.
    dn::initOpenNurbs();
    dn::Document doc;
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    doc.setNodeGraph(text);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_nodes.3dm").string();
    CHECK(dn::write3dm(doc, path));
    dn::Document read;
    CHECK(dn::read3dm(read, path));
    CHECK(read.nodeGraph() == text && read.objects().size() == 1);
    std::filesystem::remove(path);
}

TEST(nodes_14_graph_undo)
{
    Session s;
    GraphUndo undo;
    const NodeId a = s.g.add("number"), b = s.g.add("expression");
    s.g.connect(a, "Value", b, "x");
    s.g.setValue(a, "Value", N(4));
    s.run();
    undo.record(s.g, "Move");
    s.g.move(a, 50, 60);
    CHECK(undo.undo(s.g) && s.g.node(a)->x == 0);
    // Nothing that decides a result changed: nothing to compute again (card row 10).
    CHECK(!s.g.anyDirty() && near(s.num(b), 4));
    undo.record(s.g, "Delete");
    s.g.remove(a);
    CHECK(s.g.links().empty());
    CHECK(undo.undo(s.g) && s.g.node(a) && s.g.links().size() == 1 && undo.canRedo());
    CHECK(undo.redo(s.g) && !s.g.node(a));
    CHECK(undo.undo(s.g) && s.g.node(a));
    s.run();
    CHECK(near(s.num(b), 4));
    const unsigned rev = s.g.revision();
    undo.record(s.g, "Set");
    s.g.setValue(a, "Value", N(9));
    CHECK(undo.undo(s.g) && s.g.revision() > rev);  // undo is a change the editor sees
}

TEST(nodes_15_pick_from_model_follows_the_model)
{
    ensureCommands();
    Session s;
    const auto id = s.model.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 2)));
    const dn::Object* o = s.model.find(id);
    char uuid[64];
    ON_UuidToString(o->uuid, uuid);
    const NodeId pick = s.g.add("model.pick"), ex = s.g.add("cmd:surface.extrude_crv");
    s.g.setRefs(pick, {uuid});
    s.g.connect(pick, "Geometry", ex, "Curve");
    s.g.modelChanged(s.model);
    s.run();
    const ON_Brep* b = s.out(ex).empty() ? nullptr : brepOf(s.out(ex)[0]);
    CHECK(b && near(b->BoundingBox().m_min.x, -2));
    // Card row 12: the curve moves in the model; the node and the extrusion follow.
    const ON_Xform xf = ON_Xform::TranslationTransformation(ON_3dVector(100, 0, 0));
    std::unique_ptr<ON_Geometry> moved(o->geometry->Duplicate());
    moved->Transform(xf);
    CHECK(s.model.replace(id, *moved, &xf));
    s.g.modelChanged(s.model);
    CHECK(s.g.state(pick)->dirty && s.g.state(ex)->dirty);
    s.run();
    b = s.out(ex).empty() ? nullptr : brepOf(s.out(ex)[0]);
    CHECK(b && near(b->BoundingBox().m_min.x, 98));
    // Gone from the model: a warning.
    s.model.remove(id);
    s.g.modelChanged(s.model);
    s.run();
    CHECK(!s.g.state(pick)->warnings.empty());
}

TEST(nodes_16_stop)
{
    Session s;
    const NodeId a = s.g.add("number"), b = s.g.add("expression"), c = s.g.add("expression");
    s.g.connect(a, "Value", b, "x");
    s.g.connect(b, "Result", c, "x");
    CHECK(s.ev.step(s.ctx));  // the number done; two to go
    CHECK(s.ev.progress() > 0 && s.ev.progress() < 1);
    s.ev.stop();
    CHECK(!s.ev.step(s.ctx) && s.g.state(b)->dirty && s.g.state(b)->stopped && s.g.state(c)->stopped);
    // A progress callback that says stop ends a command's work too.
    s.ev.resume();
    s.run();
    CHECK(!s.g.anyDirty() && !s.g.state(c)->stopped);
}

// ---- card 40F (docs/commands/batch40_plan.md): the evaluator's and the data tree's indexes give what the plain
// searches gave.

namespace {
// Graph::order() as it was before card 40F: sweeps through the nodes in their order, each taking every node whose
// inputs are all taken, until a sweep takes none.
std::vector<NodeId> sweepOrder(const Graph& g)
{
    std::map<NodeId, int> waiting;
    for (const Node& n : g.nodes()) waiting[n.id] = 0;
    for (const Link& l : g.links())
        if (waiting.count(l.from) && waiting.count(l.to)) ++waiting[l.to];
    std::vector<NodeId> out;
    std::vector<bool> done(g.nodes().size(), false);
    bool progress = true;
    while (out.size() < g.nodes().size() && progress) {
        progress = false;
        for (size_t i = 0; i < g.nodes().size(); ++i) {
            if (done[i] || waiting[g.nodes()[i].id] != 0) continue;
            done[i] = true;
            progress = true;
            out.push_back(g.nodes()[i].id);
            for (const Link& l : g.links())
                if (l.from == g.nodes()[i].id && waiting.count(l.to)) --waiting[l.to];
        }
    }
    return out;
}

struct Lcg {
    unsigned long long s;
    unsigned next(unsigned n) { return unsigned((s = s * 6364136223846793005ull + 1442695040888963407ull) >> 33) % n; }
};
}  // namespace

TEST(nodes_40f_order_same_as_sweeps)
{
    for (unsigned seed = 1; seed <= 40; ++seed) {
        Lcg r{seed};
        Graph g;
        std::vector<NodeId> ids;
        const unsigned n = 5 + r.next(60);
        for (unsigned i = 0; i < n; ++i) ids.push_back(g.add(r.next(4) ? "expression" : "number"));
        // Links both ways along the list (a node placed before what feeds it takes a later sweep); loops are refused.
        for (unsigned k = 0; k < n * 2; ++k) {
            const NodeId a = ids[r.next(n)], b = ids[r.next(n)];
            if (g.kindOf(b)->key != "expression") continue;
            const std::string out = g.kindOf(a)->key == "number" ? "Value" : "Result";
            if (r.next(3)) g.addLink(a, out, b, "x");
            else g.connect(a, out, b, "x");
        }
        // Some links and nodes taken away, some links put in another order, some nodes added again (the indexes made
        // again).
        for (unsigned k = 0; k < n / 5 && !g.links().empty(); ++k) {
            const Link l = g.links()[r.next(unsigned(g.links().size()))];
            if (r.next(2)) g.disconnect(l);
            else g.disconnect(l.to, l.in);
        }
        for (const Node& node : g.nodes())
            if (std::vector<Link> in = g.linksInto(node.id, "x"); in.size() > 1) {
                std::reverse(in.begin(), in.end());
                CHECK(g.reorderLinks(node.id, "x", in));
                break;
            }
        for (unsigned k = 0; k < n / 6; ++k) g.remove(ids[r.next(n)]);
        for (unsigned k = 0; k < 3; ++k) g.add("number");
        CHECK(g.order() == sweepOrder(g));
        // Every link into an input, in wiring order, as a look through all the links finds them.
        for (const Node& node : g.nodes()) {
            std::vector<Link> want;
            for (const Link& l : g.links())
                if (l.to == node.id && l.in == "x") want.push_back(l);
            CHECK(g.linksInto(node.id, "x") == want);
            CHECK(g.node(node.id) == &node);
        }
        // A copy has the same order and computes the same.
        Graph copy = g;
        CHECK(copy.order() == g.order());
    }
}

TEST(nodes_40f_tree_at_index)
{
    // at() by the index finds what the look from the end found: the last branch with the path, made at the end when none.
    auto linear = [](Tree& t, const Path& p) -> Data& {
        for (auto it = t.branches.rbegin(); it != t.branches.rend(); ++it)
            if (it->path == p) return it->items;
        t.branches.push_back({p, {}});
        return t.branches.back().items;
    };
    Lcg r{7};
    Tree a, b;
    for (int i = 0; i < 4000; ++i) {
        const Path p{int(r.next(3)), int(r.next(40)), int(r.next(30))};
        a.at(p).push_back(Value::number(i));
        linear(b, p).push_back(Value::number(i));
        if (i == 1500) {  // the same path twice, put there by hand: the last one is used
            a.branches.push_back({p, {}});
            b.branches.push_back({p, {}});
        }
        if (i == 2500) {  // branches taken away under the index
            a.branches.erase(a.branches.begin() + 3, a.branches.begin() + 50);
            b.branches.erase(b.branches.begin() + 3, b.branches.begin() + 50);
        }
        if (i == 3000) {  // a copy (it starts without an index) and branches turned round
            Tree c = a;
            a = c;
            std::reverse(a.branches.begin(), a.branches.end());
            std::reverse(b.branches.begin(), b.branches.end());
        }
    }
    CHECK(a.branches.size() == b.branches.size());
    bool same = a.branches.size() == b.branches.size();
    for (size_t i = 0; same && i < a.branches.size(); ++i) {
        same = a.branches[i].path == b.branches[i].path && a.branches[i].items.size() == b.branches[i].items.size();
        for (size_t k = 0; same && k < a.branches[i].items.size(); ++k)
            same = *a.branches[i].items[k].asNumber() == *b.branches[i].items[k].asNumber();
    }
    CHECK(same);
}

TEST(nodes_40f_file_loop_refused)
{
    // A file whose links close a loop: the one closing it is left out, as when each link was checked as it was read.
    Graph g;
    const NodeId a = g.add("expression"), b = g.add("expression"), c = g.add("expression"), n = g.add("number");
    g.connect(n, "Value", a, "x");
    g.connect(a, "Result", b, "x");
    g.connect(b, "Result", c, "x");
    auto root = dn::json::parse(writeGraph(g));
    CHECK(root.has_value());
    for (auto& [key, v] : root->fields)
        if (key == "links") {
            dn::json::Value o = dn::json::Value::object();
            o.set("from", dn::json::Value::number(double(c)));
            o.set("out", dn::json::Value::string("Result"));
            o.set("to", dn::json::Value::number(double(a)));
            o.set("in", dn::json::Value::string("x"));
            v.items.insert(v.items.begin() + 1, o);  // c -> a read before b -> c: then b -> c closes the loop
        }
    Graph back;
    std::string why;
    CHECK(readGraph(dn::json::write(*root), back, &why));
    Graph want;
    for (const Node& node : g.nodes()) want.insert(node);
    want.addLink(n, "Value", a, "x");
    want.addLink(c, "Result", a, "x");
    want.addLink(a, "Result", b, "x");
    want.addLink(b, "Result", c, "x");  // refused: c -> a -> b -> c
    CHECK(back.links() == want.links());
    CHECK(back.links().size() == 3 && back.order().size() == 4);
    // Without a loop every link is kept, in the file's order.
    Graph plain;
    CHECK(readGraph(writeGraph(g), plain, &why));
    CHECK(plain.links() == g.links());
}

// Card 40L (docs/commands/batch40_plan.md): a frozen node keeps its result; a change before it stops at it (what follows
// is not computed again); a pass with it dirty still ends; its state goes back through `finished` (as the editor's
// thread hands results back); undo and redo keep its result; the file keeps "frozen" only when it is; thawed it computes.
TEST(nodes_40l_frozen)
{
    Session s;
    const NodeId a = s.g.add("number"), b = s.g.add("expression"), c = s.g.add("expression");
    s.g.setValue(b, "Expression", {Value::text("x*2")});
    s.g.setValue(c, "Expression", {Value::text("x+1")});
    s.g.connect(a, "Value", b, "x");
    s.g.connect(b, "Result", c, "x");
    s.g.setValue(a, "Value", N(3));
    s.run();
    CHECK(near(s.num(b), 6) && near(s.num(c), 7));
    // Frozen: nothing computes; freezing does not move the graph's data stamp (nothing is to compute again).
    const std::uint64_t data0 = s.g.dataRevision();
    const unsigned rb = s.g.state(b)->revision, rc = s.g.state(c)->revision;
    CHECK(s.g.setFrozen(b, true) && s.g.node(b)->frozen);
    CHECK(s.g.dataRevision() == data0);
    CHECK(!s.g.anyDirty() && !s.ev.step(s.ctx));
    // A change upstream: marked up to it (as a Data Dam), not past it; the node before it computes, it and what follows
    // it do not (it is left as it is, its revision unchanged).
    s.g.setValue(a, "Value", N(10));
    CHECK(s.g.dataRevision() != data0);
    CHECK(s.g.state(a)->dirty && s.g.state(b)->dirty && !s.g.state(c)->dirty);
    s.run();
    CHECK(near(s.num(a), 10) && near(s.num(b), 6) && near(s.num(c), 7));
    CHECK(s.g.state(b)->revision == rb && s.g.state(c)->revision == rc);
    // Recompute everything: it is dirty, the pass still ends (a bounded number of steps), it keeps its result and
    // revision, and the evaluator tells it as a result (finished) with the same state.
    {
        std::vector<NodeId> told;
        bool same = false;
        s.ev.finished = [&](NodeId id, const NodeState& st) {
            told.push_back(id);
            if (id == b) same = !st.dirty && st.revision == rb && st.outputs.size() == 1 && st.outputs[0].size() == 1 && near(*st.outputs[0][0].asNumber(), 6);
        };
        s.g.markAllDirty();
        int steps = 0;
        while (s.ev.step(s.ctx) && steps < 1000) ++steps;
        CHECK(steps < 1000);
        CHECK(!s.ev.step(s.ctx) && !s.g.anyDirty());
        CHECK(std::find(told.begin(), told.end(), b) != told.end() && same);
        CHECK(near(s.num(b), 6) && s.g.state(b)->revision == rb);
        CHECK(near(s.num(c), 7));  // computed again from the frozen 6
        s.ev.finished = nullptr;
    }
    // As the editor computes: on a copy, states handed back through finished; the shown graph ends with nothing dirty.
    {
        s.g.markAllDirty();
        Graph work = s.g;
        Evaluator ev(work);
        ev.finished = [&](NodeId id, const NodeState& st) {
            if (NodeState* mine = s.g.state(id)) *mine = st;
        };
        int steps = 0;
        while (ev.step(s.ctx) && steps < 1000) ++steps;
        CHECK(steps < 1000 && !s.g.anyDirty());
        CHECK(near(s.num(b), 6) && s.g.state(b)->revision == rb);
    }
    // Undo and redo (states adopted by readGraph): a change made while frozen, undone and redone, keeps the frozen result.
    GraphUndo undo;
    undo.record(s.g, "Value");
    s.g.setValue(a, "Value", N(20));
    s.run();
    CHECK(near(s.num(b), 6));
    CHECK(undo.undo(s.g));
    s.run();
    CHECK(near(s.num(a), 10) && near(s.num(b), 6) && s.g.state(b)->revision == rb);
    CHECK(undo.redo(s.g));
    s.run();
    CHECK(near(s.num(a), 20) && near(s.num(b), 6) && s.g.state(b)->revision == rb && s.g.node(b)->frozen);
    // A watch put on it while frozen (its props change, card 40K) and undone keeps it too.
    undo.record(s.g, "Watch");
    s.g.setProp(b, "watch.out.Result", "40,0");
    s.run();
    CHECK(undo.undo(s.g));
    s.run();
    CHECK(near(s.num(b), 6) && s.g.state(b)->revision == rb);
    // The file: "frozen" only when it is; read back frozen. Read, it has no result: it computes once, then keeps it.
    const std::string text = writeGraph(s.g);
    CHECK(text.find("\"frozen\"") != std::string::npos);
    {
        Session r;
        std::string why;
        CHECK(readGraph(text, r.g, &why));
        CHECK(r.g.node(b) && r.g.node(b)->frozen && !r.g.node(c)->frozen);
        r.run();
        CHECK(near(r.num(b), 40) && near(r.num(c), 41));
        r.g.setValue(a, "Value", N(1));
        r.run();
        CHECK(near(r.num(b), 40) && near(r.num(c), 41));
    }
    // Thawed: it and what follows it compute from what it is given now. Undoing the thaw freezes it again.
    undo.record(s.g, "Thaw");
    CHECK(s.g.setFrozen(b, false));
    CHECK(s.g.state(b)->dirty && s.g.state(c)->dirty);
    s.run();
    CHECK(near(s.num(b), 40) && near(s.num(c), 41) && s.g.state(b)->revision > rb);
    CHECK(writeGraph(s.g).find("\"frozen\"") == std::string::npos);
    CHECK(undo.undo(s.g));
    s.run();
    CHECK(s.g.node(b)->frozen && near(s.num(b), 40));
    s.g.setValue(a, "Value", N(2));
    s.run();
    CHECK(near(s.num(b), 40) && near(s.num(c), 41));
    // Frozen and bypassed: frozen wins (it keeps what it has).
    s.g.setBypass(b, true);
    s.run();
    CHECK(near(s.num(b), 40));
}
