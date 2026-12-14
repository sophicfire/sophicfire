// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 24 card N (docs/commands/model_inputs_nodes.md): special inputs (value list, graph mapper, gradient, MD slider,
// gene pool, button, timer, data dam, timeline, colour swatch, data output and input), importers (coordinates, 3dm,
// content, image, SHP, PDB, text), model access through Bake (query objects on a layer, move, bake with their layer and
// colour; layers, blocks, user text, styles, linetypes, hatch patterns, views, location, drafting), content filters,
// annotations, units, and the evolutionary solver (genetic and annealing) reaching near 0 and restoring its best genome.
#include <cmath>
#include <filesystem>
#include <fstream>

#include "core/Document.h"
#include "core/File3dm.h"
#include "core/nodes/Bake.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Evolve.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/Player.h"
#include "core/nodes/SpecialInputs.h"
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
    const Data& out(NodeId id, size_t o = 0)
    {
        static const Data none;
        const NodeState* s = g.state(id);
        return s && o < s->outputs.size() ? s->outputs[o] : none;
    }
    double num(NodeId id, size_t o = 0, size_t i = 0)
    {
        const Data& d = out(id, o);
        if (i >= d.size()) return NAN;
        const auto v = convert(d[i], Type::Number);
        return v ? *v->asNumber() : NAN;
    }
    std::string text(NodeId id, size_t o = 0, size_t i = 0)
    {
        const Data& d = out(id, o);
        return i < d.size() ? toText(d[i]) : std::string();
    }
    std::string error(NodeId id) { return g.state(id) ? g.state(id)->error : std::string("(no state)"); }
};

bool near(double a, double b, double tol = 1e-9) { return std::abs(a - b) <= tol; }

std::filesystem::path scratchDir()
{
    auto d = std::filesystem::temp_directory_path() / "dnurbs_model_inputs_test";
    std::filesystem::create_directories(d);
    return d;
}

void writeFile(const std::filesystem::path& p, const std::string& text)
{
    std::ofstream f(p, std::ios::binary);
    f << text;
}

}  // namespace

TEST(model_inputs_1_special_inputs)
{
    using namespace dn::nodes::special;
    Session s;
    // Value list: Name=Value lines, the selection picks; values read as numbers when they are.
    const NodeId vl = s.g.add("input.valuelist");
    s.g.setProp(vl, "valuelist.items", "Small=1\nMedium=2.5\nLarge=wide");
    s.g.setProp(vl, "valuelist.selected", "1");
    s.run();
    CHECK(near(s.num(vl), 2.5) && s.text(vl, 1) == "Medium");
    s.g.setProp(vl, "valuelist.selected", "0,2");
    s.run();
    CHECK(s.out(vl).size() == 2 && s.text(vl, 0, 1) == "wide" && s.text(vl, 1, 1) == "Large");
    CHECK(readSelection("9", 3) == std::vector<int>{0});  // out of range: the first

    // Graph mapper: each type maps 0..1; handles dragged change the curve.
    for (const std::string& t : graphTypes()) {
        const auto p = graphDefaults(t);
        for (double x : {0.0, 0.25, 0.5, 1.0}) CHECK(std::isfinite(graphValue(t, p, x)));
    }
    CHECK(near(graphValue("linear", {0, 1}, 0.3), 0.3));
    CHECK(near(graphValue("gaussian", {0.5, 0.15, 1}, 0.5), 1));
    CHECK(near(graphValue("parabola", {0.5, 1, 4}, 0), 0));
    CHECK(near(graphValue("bezier", {0, 0.4, 0, 0.6, 1, 1}, 0.5), 0.5, 1e-6));  // symmetric S: the middle is 0.5
    CHECK(near(graphValue("power", {2}, 0.5), 0.25));
    {
        auto p = dragGraphHandle("linear", {0, 1}, 1, 1, 3);
        CHECK(near(graphValue("linear", p, 1), 3));
        p = dragGraphHandle("gaussian", graphDefaults("gaussian"), 0, 0.3, 2);
        CHECK(near(graphValue("gaussian", p, 0.3), 2));
        p = dragGraphHandle("power", {2}, 0, 0.5, 0.5);
        CHECK(near(p[0], 1, 1e-9));
        const auto h = graphHandles("parabola", {0.5, 1, 4});
        p = dragGraphHandle("parabola", {0.5, 1, 4}, 1, h[1].first, 0.5);
        CHECK(near(graphValue("parabola", p, 0.75), 0.5, 1e-9));
    }
    const NodeId range = s.g.add("list.range");
    s.g.setValue(range, "Count", {Value::integer(5)});
    const NodeId gm = s.g.add("input.graphmapper");
    s.g.setProp(gm, "graph.type", "linear");
    s.g.setProp(gm, "graph.params", "2,6");
    s.g.connect(range, "Range", gm, "Values");
    s.run();
    CHECK(s.out(gm).size() == 5 && near(s.num(gm, 0, 0), 2) && near(s.num(gm, 0, 4), 6) && near(s.num(gm, 0, 2), 4));
    s.g.setProp(gm, "graph.domain", "0,2,0,10");  // x 0..2 (so the range 0..1 is the first half), y scaled by 10
    s.run();
    CHECK(near(s.num(gm, 0, 4), 40));
    s.g.setProp(gm, "graph.type", "nonsense");
    s.run();
    CHECK(!s.error(gm).empty());

    // Gradient: linear between stops, clamped.
    const auto stops = readStops("0:#000000;1:#ffffff");
    CHECK(gradientAt(stops, 0.5) == 0x808080u || gradientAt(stops, 0.5) == 0x7f7f7fu);
    CHECK(gradientAt(stops, -1) == 0 && gradientAt(stops, 2) == 0xffffffu);
    CHECK(readStops(stopsText(stops)).size() == 2);
    const NodeId gr = s.g.add("input.gradient");
    s.g.setProp(gr, "gradient.stops", "0:#ff0000;1:#0000ff");
    s.g.setValue(gr, "Parameter", {Value::number(1)});
    s.run();
    CHECK(s.text(gr) == "#0000ff");

    // MD slider, colour swatch, gene pool, timeline.
    const NodeId md = s.g.add("input.mdslider");
    s.g.setProp(md, "md.value", "0.25,0.75");
    s.g.setProp(md, "md.domain", "0,10,-1,1");
    const NodeId sw = s.g.add("input.colour");
    s.g.setProp(sw, "colour.value", "255,128,0");
    const NodeId gp = s.g.add("input.genepool");
    s.g.setProp(gp, "genes.count", "4");
    s.g.setProp(gp, "genes.min", "0");
    s.g.setProp(gp, "genes.max", "10");
    s.g.setProp(gp, "genes.values", "1,2,30");
    const NodeId tl = s.g.add("input.timeline");
    s.g.setProp(tl, "timeline.keys", "0:0;0.5:10;1:0");
    s.g.setProp(tl, "timeline.t", "0.25");
    s.run();
    const auto* p = s.out(md).empty() ? nullptr : s.out(md)[0].asPoint();
    CHECK(p && near(p->x, 2.5) && near(p->y, 0.5));
    CHECK(s.text(sw) == "#ff8000");
    CHECK(s.out(gp).size() == 4 && near(s.num(gp, 0, 2), 10) && near(s.num(gp, 0, 3), 5));  // clamped; missing: the middle
    CHECK(near(s.num(tl), 5));

    // Button and timer: live counters by node id, recomputed when marked.
    const NodeId bt = s.g.add("input.button");
    const NodeId tm = s.g.add("input.timer");
    s.run();
    CHECK(s.text(bt) == "No" && near(s.num(tm), 0));
    setCounter(liveKey(*s.g.node(bt), "button"), 1);
    setCounter(liveKey(*s.g.node(tm), "timer"), 3);
    s.g.markDirty(bt);
    s.g.markDirty(tm);
    s.run();
    CHECK(s.text(bt) == "Yes" && near(s.num(tm), 3) && near(s.num(tm, 1), 1.5));
    setCounter(liveKey(*s.g.node(bt), "button"), 0);
}

TEST(model_inputs_2_data_dam_and_data_files)
{
    using namespace dn::nodes::special;
    Session s;
    const NodeId num = s.g.add("number");
    s.g.setValue(num, "Value", {Value::number(1)});
    const NodeId dam = s.g.add("input.dam");
    const NodeId expr = s.g.add("expression");
    s.g.setValue(expr, "Expression", {Value::text("x*10")});
    s.g.connect(num, "Value", dam, "Data");
    s.g.connect(dam, "Data", expr, "x");
    s.run();
    CHECK(near(s.num(expr), 10));
    const unsigned rev = s.g.state(expr)->revision;
    // A new value stops at the dam: the dam computes (and says it waits), what follows does not.
    s.g.setValue(num, "Value", {Value::number(2)});
    CHECK(!s.g.state(expr)->dirty);
    s.run();
    CHECK(s.g.state(expr)->revision == rev && near(s.num(expr), 10));
    CHECK(s.text(dam, 1) == "Yes");
    // Released: the held value goes on.
    const std::string key = liveKey(*s.g.node(dam), "dam") + ":release";
    setCounter(key, counter(key) + 1);
    s.g.markDirty(dam);
    s.run();
    CHECK(near(s.num(expr), 20) && s.text(dam, 1) == "No");

    // Data Output writes a tree (numbers, text, points, geometry); Data Input reads it back.
    const auto file = (scratchDir() / "tree.dndata").string();
    const NodeId pts = s.g.add("list");
    const NodeId pt = s.g.add("point");
    s.g.setValue(pt, "X", {Value::number(3)});
    const NodeId circle = s.g.add("crv.circle");
    s.g.connect(pt, "Point", pts, "A");
    s.g.connect(circle, "Circle", pts, "B");
    s.g.setValue(pts, "C", {Value::text("hello"), Value::integer(7)});
    const NodeId outN = s.g.add("data.output");
    s.g.connect(pts, "List", outN, "Data");
    s.g.setModifiers(outN, false, "Data", unsigned(ModGraft));
    s.g.setValue(outN, "File", {Value::text(file)});
    s.run();
    CHECK(near(s.num(outN), 0));  // Write off: nothing written
    s.g.setValue(outN, "Write", {Value::boolean(true)});
    s.run();
    CHECK(near(s.num(outN), 4) && std::filesystem::exists(file));
    const NodeId inN = s.g.add("data.input");
    s.g.setValue(inN, "File", {Value::text(file)});
    s.run();
    const NodeState* st = s.g.state(inN);
    CHECK(st && st->error.empty() && st->trees.size() == 1 && st->trees[0].branches.size() == 4);
    CHECK(st && st->outputs[0].size() == 4 && st->outputs[0][0].asPoint() && near(st->outputs[0][0].asPoint()->x, 3));
    CHECK(st && st->outputs[0].size() == 4 && st->outputs[0][1].asGeometry() && ON_Curve::Cast(st->outputs[0][1].asGeometry()->get()));
    CHECK(st && st->outputs[0].size() == 4 && toText(st->outputs[0][2]) == "hello" && st->outputs[0][3].asInteger());
}

TEST(model_inputs_3_importers)
{
    Session s;
    const auto dir = scratchDir();
    // Coordinates from CSV (a header line, a comment, an x,y line: z = 0).
    writeFile(dir / "pts.csv", "x,y,z\n1,2,3\n# a note\n4, 5, 6\n7,8\n\n");
    const NodeId ic = s.g.add("import.coords");
    s.g.setValue(ic, "File", {Value::text((dir / "pts.csv").string())});
    s.run();
    CHECK(s.out(ic).size() == 3 && s.out(ic)[1].asPoint() && near(s.out(ic)[1].asPoint()->y, 5) && near(s.out(ic)[2].asPoint()->z, 0));
    CHECK(!s.g.state(ic)->warnings.empty());  // the header line
    // Read File.
    const NodeId rf = s.g.add("import.readfile");
    s.g.setValue(rf, "File", {Value::text((dir / "pts.csv").string())});
    s.run();
    CHECK(s.out(rf).size() == 6 && s.text(rf) == "x,y,z");

    // Import 3DM: a file with two layers; the objects of one layer, with their attributes.
    {
        dn::Document src;
        dn::Layer walls = src.newLayer();
        walls.name = "Walls";
        walls.color = ON_Color(200, 0, 0);
        const int wl = src.addLayer(walls);
        const auto a = src.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), wl);
        src.setObjectName(a, "wall A");
        src.setObjectColor(a, ON_Color(0, 0, 255));
        src.add(ON_Point(ON_3dPoint(1, 1, 1)), 0);
        dn::BlockDefinition b;
        ON_CreateUuid(b.id);
        b.name = "Chair";
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0));
        b.members.push_back(m);
        src.setBlock(b);
        std::string why;
        CHECK(dn::write3dm(src, (dir / "two.3dm").string(), &why));
    }
    const NodeId i3 = s.g.add("import.3dm");
    s.g.setValue(i3, "File", {Value::text((dir / "two.3dm").string())});
    s.g.setValue(i3, "Layer", {Value::text("Walls")});
    s.run();
    CHECK(s.out(i3).size() == 1 && s.text(i3, 1) == "Walls");
    if (!s.out(i3).empty()) {
        const auto at = model::attrsOf(**s.out(i3)[0].asGeometry());
        CHECK(at.name == std::string("wall A") && at.colour && *at.colour == ON_Color(0, 0, 255) && !at.uuid);
    }
    const NodeId icn = s.g.add("import.content");
    s.g.setValue(icn, "File", {Value::text((dir / "two.3dm").string())});
    s.run();
    CHECK(s.out(icn, 0).size() == 2 && s.out(icn, 1).size() >= 2 && s.out(icn, 5).size() == 1);
    CHECK(!s.out(icn, 5).empty() && model::contentOf(s.out(icn, 5)[0]) && model::contentOf(s.out(icn, 5)[0])->members.size() == 1);

    // Import Image: a 2 x 2 BMP (red, green / blue, white), sampled 2 x 2.
    {
        std::string bmp = "BM";
        auto u32 = [&](unsigned v) { for (int i = 0; i < 4; ++i) bmp += char((v >> (8 * i)) & 255); };
        auto u16 = [&](unsigned v) { bmp += char(v & 255), bmp += char((v >> 8) & 255); };
        u32(54 + 16), u32(0), u32(54), u32(40), u32(2), u32(2), u16(1), u16(24), u32(0), u32(16), u32(2835), u32(2835), u32(0), u32(0);
        // rows bottom first, BGR, padded to 4 bytes: bottom row blue, white; top row red, green.
        bmp += std::string("\xff\x00\x00\xff\xff\xff\x00\x00", 8);
        bmp += std::string("\x00\x00\xff\x00\xff\x00\x00\x00", 8);
        writeFile(dir / "four.bmp", bmp);
    }
    const NodeId ii = s.g.add("import.image");
    s.g.setValue(ii, "File", {Value::text((dir / "four.bmp").string())});
    s.g.setValue(ii, "X Samples", {Value::integer(2)});
    s.g.setValue(ii, "Width", {Value::number(10)});
    s.run();
    CHECK(s.error(ii).empty() && s.out(ii, 0).size() == 1 && s.out(ii, 1).size() == 4);
    CHECK(s.text(ii, 2, 0) == "#0000ff" && s.text(ii, 2, 3) == "#00ff00");  // bottom left blue, top right green
    const NodeId is = s.g.add("input.imagesampler");
    s.g.setValue(is, "File", {Value::text((dir / "four.bmp").string())});
    s.g.setValue(is, "UV", {Value::point(ON_3dPoint(0.1, 0.9, 0))});
    s.g.setValue(is, "Channel", {Value::text("Red")});
    s.run();
    CHECK(s.text(is) == "#ff0000" && near(s.num(is, 1), 1));

    // A shapefile written here: a point, a polyline of two parts and a polygon.
    {
        std::string d;
        auto be = [&](unsigned v) { for (int i = 3; i >= 0; --i) d += char((v >> (8 * i)) & 255); };
        auto le = [&](unsigned v) { for (int i = 0; i < 4; ++i) d += char((v >> (8 * i)) & 255); };
        auto dbl = [&](double v) { d += std::string(reinterpret_cast<const char*>(&v), 8); };
        be(9994);
        for (int i = 0; i < 5; ++i) be(0);
        be(0);  // length, not read
        le(1000), le(3);
        for (int i = 0; i < 8; ++i) dbl(0);
        // record 1: point (type 1)
        be(1), be(10), le(1), dbl(5), dbl(6);
        // record 2: polyline, 2 parts, 4 points
        be(2), be((44 + 8 + 64) / 2), le(3);
        for (int i = 0; i < 4; ++i) dbl(0);
        le(2), le(4), le(0), le(2);
        dbl(0), dbl(0), dbl(1), dbl(0), dbl(5), dbl(5), dbl(6), dbl(6);
        // record 3: polygon, 1 part, 4 points (closed)
        be(3), be((44 + 4 + 64) / 2), le(5);
        for (int i = 0; i < 4; ++i) dbl(0);
        le(1), le(4), le(0);
        dbl(0), dbl(0), dbl(2), dbl(0), dbl(2), dbl(2), dbl(0), dbl(0);
        writeFile(dir / "shapes.shp", d);
    }
    const NodeId shp = s.g.add("import.shp");
    s.g.setValue(shp, "File", {Value::text((dir / "shapes.shp").string())});
    s.run();
    CHECK(s.error(shp).empty() && s.out(shp, 0).size() == 1 && s.out(shp, 1).size() == 2 && s.out(shp, 2).size() == 1 && near(s.num(shp, 3), 3));
    if (s.out(shp, 2).size() == 1) CHECK(ON_Curve::Cast(s.out(shp, 2)[0].asGeometry()->get())->IsClosed());

    // PDB: two carbons and an oxygen; bonds by distance.
    writeFile(dir / "mol.pdb",
              "ATOM      1  C1  LIG A   1       0.000   0.000   0.000  1.00  0.00           C\n"
              "ATOM      2  C2  LIG A   1       1.500   0.000   0.000  1.00  0.00           C\n"
              "HETATM    3  O1  LIG A   1       5.000   0.000   0.000  1.00  0.00           O\n");
    const NodeId pdb = s.g.add("import.pdb");
    s.g.setValue(pdb, "File", {Value::text((dir / "mol.pdb").string())});
    s.run();
    CHECK(s.out(pdb, 0).size() == 3 && s.text(pdb, 1, 2) == "O" && s.text(pdb, 3) == "A" && s.out(pdb, 4).size() == 1);

    // Query Directory finds the files written above.
    const NodeId qd = s.g.add("content.dir");
    s.g.setValue(qd, "Directory", {Value::text(dir.string())});
    s.g.setValue(qd, "Name", {Value::text("*.csv")});
    s.run();
    CHECK(s.out(qd, 2).size() == 1);
}

TEST(model_inputs_4_query_move_bake)
{
    Session s;
    dn::Layer walls = s.model.newLayer();
    walls.name = "Walls";
    const int wl = s.model.addLayer(walls);
    const auto a = s.model.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), wl);
    s.model.setObjectColor(a, ON_Color(10, 20, 30));
    s.model.setObjectUserStrings(a, {{"Material", "Brick"}});
    s.model.add(ON_LineCurve(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 0)), wl);
    s.model.add(ON_Point(ON_3dPoint(1, 1, 1)), 0);
    // Query the objects on Walls, move them up, bake: they keep their layer and colour.
    const NodeId q = s.g.add("model.objects");
    s.g.setValue(q, "Layer", {Value::text("Walls")});
    const NodeId mv = s.g.add("xf.move");
    s.g.connect(q, "Objects", mv, "Geometry");
    s.run();
    CHECK(s.out(q).size() == 2 && s.out(mv).size() == 2);
    const size_t before = s.model.objects().size();
    const auto ids = bake(s.g, {mv}, s.model);
    CHECK(ids.size() == 2 && s.model.objects().size() == before + 2);
    if (ids.size() == 2) {
        const dn::Object* o = s.model.find(ids[0]);
        CHECK(o && o->layer == wl && o->color == ON_Color(10, 20, 30));
        // Card 34E: after the object's own user text, the bake's tie to the graph (dnurbs.bake).
        CHECK(o && o->userStrings.size() == 2 && o->userStrings[0].second == "Brick" && o->userStrings[1].first == dn::nodes::kBakeKey);
        CHECK(o && o->geometry && std::abs(o->geometry->BoundingBox().m_min.z - 10) < 1e-9);
        ON_wString us;
        CHECK(o && !o->geometry->GetUserString(L"dnurbs.layer", us));  // the strings are taken off
    }
    CHECK(s.model.undo() && s.model.objects().size() == before);  // one undo step
    // The query follows the model.
    s.model.add(ON_LineCurve(ON_3dPoint(0, 9, 0), ON_3dPoint(10, 9, 0)), wl);
    s.g.modelChanged(s.model);
    CHECK(s.g.state(q)->dirty);
    s.run();
    CHECK(s.out(q).size() == 3);

    // Model Object sets attributes; a new layer is made when baked; Object Details reads where it came from.
    const NodeId mo = s.g.add("model.object");
    s.g.connect(q, "Objects", mo, "Object");
    s.g.setValue(mo, "Layer", {Value::text("Moved::Up")});
    s.g.setValue(mo, "Colour", {Value::text("#00ff00")});
    s.g.setValue(mo, "Name", {Value::text("moved")});
    const NodeId det = s.g.add("import.details");
    s.g.connect(q, "Objects", det, "Object");
    s.run();
    CHECK(s.text(det, 1) == "Yes" && s.text(det, 3) == "Walls");
    const auto ids2 = bake(s.g, {mo}, s.model);
    CHECK(ids2.size() == 3);
    const int up = model::findLayer(s.model, "Moved::Up");
    CHECK(up >= 0 && s.model.layers()[size_t(up)].parent >= 0);
    if (!ids2.empty()) CHECK(s.model.find(ids2[0])->layer == up && s.model.find(ids2[0])->name == "moved");

    // User text, visibility and the attribute nodes.
    const NodeId ut = s.g.add("model.usertext");
    s.g.connect(q, "Objects", ut, "Object");
    s.g.setValue(ut, "Keys", {Value::text("Fire"), Value::text("Material")});
    s.g.setValue(ut, "Values", {Value::text("60"), Value::text("")});
    s.run();
    CHECK(s.text(ut, 1) == "Fire" && s.out(ut, 1).size() == s.out(q).size());  // each object: Material removed, Fire added
    const NodeId pc = s.g.add("model.attr.printcolour");
    s.g.connect(q, "Objects", pc, "Object");
    s.run();
    CHECK(s.text(pc, 2) == "Layer");
    s.g.setValue(pc, "Colour", {Value::text("1,2,3")});
    s.run();
    CHECK(s.text(pc, 1) == "#010203" && s.text(pc, 2) == "Object");

    // Explode: a polycurve into its segments.
    {
        auto poly = std::make_unique<ON_PolyCurve>();
        poly->Append(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
        poly->Append(new ON_LineCurve(ON_3dPoint(1, 0, 0), ON_3dPoint(1, 1, 0)));
        s.model.add(*poly, wl);
    }
    const NodeId q2 = s.g.add("model.objects");
    s.g.setValue(q2, "Type", {Value::text("Curve")});
    s.g.setValue(q2, "Layer", {Value::text("Walls")});
    const NodeId ex = s.g.add("model.explode");
    s.g.connect(q2, "Objects", ex, "Object");
    s.run();
    CHECK(s.out(ex).size() == s.out(q2).size() + 1);
}

TEST(model_inputs_5_layers_blocks_definitions)
{
    Session s;
    // A layer made and coloured; another hidden.
    const NodeId ml = s.g.add("model.layer");
    s.g.setValue(ml, "Layer", {Value::text("Site::Trees")});
    s.g.setValue(ml, "Colour", {Value::text("#208020")});
    const NodeId hl = s.g.add("model.layer.hide");
    s.g.setValue(hl, "Layer", {Value::text("Site")});
    // A block definition from two curves and an instance of it.
    const NodeId c1 = s.g.add("crv.circle");
    const NodeId bd = s.g.add("model.block");
    s.g.setValue(bd, "Name", {Value::text("Ring")});
    s.g.connect(c1, "Circle", bd, "Objects");
    const NodeId bi = s.g.add("model.block.instance");
    s.g.connect(bd, "Definition", bi, "Definition");
    s.g.setValue(bi, "Scale", {Value::number(2)});
    // A linetype, a hatch pattern, a style, a view, the location and the drafting scales.
    const NodeId lt = s.g.add("draft.linetype");
    s.g.setValue(lt, "Name", {Value::text("Long Dash")});
    s.g.setValue(lt, "Segments", {Value::number(5), Value::number(-1)});
    const NodeId hline = s.g.add("draft.hatchline");
    const NodeId hp = s.g.add("draft.hatchpattern");
    s.g.setValue(hp, "Name", {Value::text("Diagonal")});
    s.g.connect(hline, "Line", hp, "Lines");
    const NodeId st = s.g.add("annot.style");
    s.g.setValue(st, "Name", {Value::text("Big")});
    s.g.setValue(st, "Text Height", {Value::number(7)});
    const NodeId vw = s.g.add("view.model");
    s.g.setValue(vw, "Name", {Value::text("Front Door")});
    s.g.setValue(vw, "Location", {Value::point(ON_3dPoint(0, -50, 10))});
    s.g.setValue(vw, "Target", {Value::point(ON_3dPoint(0, 0, 5))});
    const NodeId loc = s.g.add("model.location.set");
    s.g.setValue(loc, "Latitude", {Value::number(31.2)});
    s.g.setValue(loc, "Longitude", {Value::number(121.5)});
    const NodeId dr = s.g.add("draft.scale");
    s.g.setValue(dr, "Linetype Scale", {Value::number(2)});
    s.run();
    for (NodeId id : {ml, hl, bd, bi, lt, hline, hp, st, vw, loc, dr}) CHECK(s.error(id).empty());
    const auto ids = bake(s.g, {ml, hl, bd, bi, lt, hp, st, vw, loc, dr}, s.model);
    CHECK(ids.size() == 1);  // the instance; the rest are definitions
    const int trees = model::findLayer(s.model, "Site::Trees");
    CHECK(trees >= 0 && s.model.layers()[size_t(trees)].color == ON_Color(0x20, 0x80, 0x20));
    const int site = model::findLayer(s.model, "Site");
    CHECK(site >= 0 && !s.model.layers()[size_t(site)].visible);
    const dn::BlockDefinition* ring = s.model.blockNamed("Ring");
    CHECK(ring && ring->members.size() == 1);
    if (!ids.empty() && ring) {
        const auto* ref = ON_InstanceRef::Cast(s.model.find(ids[0])->geometry.get());
        CHECK(ref && ref->m_instance_definition_uuid == ring->id && std::abs(ref->m_xform[0][0] - 2) < 1e-12);
    }
    CHECK(s.model.linetypeIndex(L"Long Dash") >= 0);
    bool found = false;
    for (const auto& p : s.model.hatchPatterns()) found = found || ON_wString::EqualOrdinal(p.Name(), L"Diagonal", true);
    CHECK(found);
    CHECK(dn::nodes::model::findLayer(s.model, "Site") >= 0);
    CHECK(dn::namedViewIndex(s.model.namedViews(), "Front Door") >= 0);
    CHECK(s.model.docExtras().location.set && std::abs(s.model.docExtras().location.latitude - 31.2) < 1e-9);
    CHECK(std::abs(s.model.settings().linetypeScale - 2) < 1e-12);
    // Reading back: the layer, the block's objects, the view, the location.
    s.g.modelChanged(s.model);
    const NodeId ql = s.g.add("model.layers");
    s.g.setValue(ql, "Name", {Value::text("Site::*")});
    const NodeId bd2 = s.g.add("model.block");
    s.g.setValue(bd2, "Name", {Value::text("Ring")});
    const NodeId qv = s.g.add("view.named");
    const NodeId ql2 = s.g.add("model.location");
    const NodeId qs = s.g.add("annot.styles");
    s.g.setValue(qs, "Name", {Value::text("Big")});
    s.run();
    CHECK(s.out(ql).size() == 1 && s.text(ql) == "Site::Trees");
    CHECK(s.out(bd2, 2).size() == 1 && s.out(bd2, 0).empty());
    CHECK(s.out(qv).size() == 1);
    CHECK(near(s.num(ql2, 1), 121.5));
    CHECK(s.out(qs).size() == 1 && near(s.num(qs, 1), 7));
    // Units.
    const NodeId cu = s.g.add("model.convertunits");
    s.g.setValue(cu, "Data", {Value::number(1500)});
    s.g.setValue(cu, "Target", {Value::text("m")});
    const NodeId us = s.g.add("model.units");
    s.g.setValue(us, "Name", {Value::text("ft")});
    s.run();
    CHECK(near(s.num(cu), 1.5) && near(s.num(us, 1), 0.3048));
}

TEST(model_inputs_6_filters_annotations_hatches)
{
    Session s;
    dn::Layer a = s.model.newLayer();
    a.name = "A";
    const int la = s.model.addLayer(a);
    for (int i = 0; i < 4; ++i) {
        const auto id = s.model.add(ON_Point(ON_3dPoint(i, 0, 0)), i < 3 ? la : 0);
        s.model.setObjectName(id, "pt" + std::to_string(i));
        s.model.setObjectUserStrings(id, {{"Size", std::to_string(i * 10)}});
    }
    const NodeId q = s.g.add("model.objects");
    const NodeId eq = s.g.add("content.filter.eq");
    s.g.setValue(eq, "Key", {Value::text("Layer")});
    s.g.setValue(eq, "Value", {Value::text("A")});
    const NodeId gt = s.g.add("content.filter.gt");
    s.g.setValue(gt, "Key", {Value::text("Size")});
    s.g.setValue(gt, "Value", {Value::number(5)});
    const NodeId andF = s.g.add("content.filter.and");
    s.g.connect(eq, "Equal", andF, "Filter A");
    s.g.connect(gt, "Greater Than", andF, "Filter B");
    const NodeId fc = s.g.add("content.filter");
    s.g.connect(q, "Objects", fc, "Content");
    s.g.connect(andF, "Filter", fc, "Filter");
    const NodeId notF = s.g.add("content.filter.not");
    s.g.connect(andF, "Filter", notF, "Filter");
    const NodeId fc2 = s.g.add("content.filter");
    s.g.connect(q, "Objects", fc2, "Content");
    s.g.connect(notF, "Filter", fc2, "Filter");
    const NodeId mt = s.g.add("content.filter.match");
    s.g.setValue(mt, "Pattern", {Value::text("PT?")});
    const NodeId fc3 = s.g.add("content.filter");
    s.g.connect(q, "Objects", fc3, "Content");
    s.g.connect(mt, "Filter", fc3, "Filter");
    const NodeId grp = s.g.add("content.group");
    s.g.connect(q, "Objects", grp, "Content");
    const NodeId ord = s.g.add("content.order");
    s.g.connect(q, "Objects", ord, "Content");
    s.g.setValue(ord, "Key", {Value::text("Size")});
    s.run();
    CHECK(s.out(q).size() == 4);
    CHECK(s.out(fc).size() == 2 && s.out(fc, 1).size() == 2);  // on A with Size 10, 20
    CHECK(s.out(fc2).size() == 2);
    CHECK(s.out(fc3).size() == 4);  // case not minded
    CHECK(s.g.state(grp)->trees[0].branches.size() == 2);
    CHECK(s.out(ord).size() == 4 && s.text(ord, 1, 3) == "30");

    // Annotations.
    const NodeId tx = s.g.add("annot.text");
    s.g.setValue(tx, "Text", {Value::text("Hello")});
    s.g.setValue(tx, "Style", {Value::text("Nonexistent")});
    const NodeId dot = s.g.add("annot.dot");
    const NodeId lin = s.g.add("annot.linear");
    const NodeId al = s.g.add("annot.aligned");
    const NodeId an = s.g.add("annot.angle");
    const NodeId circle = s.g.add("crv.circle");
    s.g.setValue(circle, "Radius", {Value::number(4)});
    const NodeId rad = s.g.add("annot.radial");
    s.g.connect(circle, "Circle", rad, "Curve");
    const NodeId cm = s.g.add("annot.centermark");
    s.g.connect(circle, "Circle", cm, "Curve");
    const NodeId ord2 = s.g.add("annot.ordinate");
    const NodeId ld = s.g.add("annot.leader");
    s.g.setValue(ld, "Points", {Value::point(ON_3dPoint(0, 0, 0)), Value::point(ON_3dPoint(5, 5, 0))});
    const NodeId rd = s.g.add("annot.read");
    s.g.connect(tx, "Text Entity", rd, "Annotation");
    const NodeId ov = s.g.add("annot.override");
    s.g.connect(lin, "Dimension", ov, "Annotation");
    s.g.setValue(ov, "Text Height", {Value::number(9)});
    s.run();
    for (NodeId id : {tx, dot, lin, al, an, rad, cm, ord2, ld, rd, ov}) CHECK(s.error(id).empty());
    CHECK(near(s.num(lin, 1), 10) && near(s.num(an, 1), 90, 1e-6) && near(s.num(rad, 1), 4) && near(s.num(ord2, 1), 10, 1e-9));
    CHECK(s.text(rd) == "Hello" && near(s.num(ov, 2), 9));
    const size_t before = s.model.objects().size();
    CHECK(bake(s.g, {tx, dot, lin, ld}, s.model).size() == 4 && s.model.objects().size() == before + 4);

    // Hatches with a standard pattern by name, and a .pat file there and back.
    const NodeId sq = s.g.add("crv.circle");
    const NodeId ht = s.g.add("draft.hatch");
    s.g.connect(sq, "Circle", ht, "Boundary");
    s.g.setValue(ht, "Pattern", {Value::text("Grid")});
    s.run();
    CHECK(s.error(ht).empty() && s.out(ht).size() == 1);
    const auto hid = bake(s.g, {ht}, s.model);
    CHECK(hid.size() == 1);
    if (hid.size() == 1) {
        const auto* h = ON_Hatch::Cast(s.model.find(hid[0])->geometry.get());
        CHECK(h && ON_wString::EqualOrdinal(s.model.hatchPattern(h->PatternIndex()).Name(), L"Grid", true));
    }
    const auto pat = (scratchDir() / "mine.pat").string();
    writeFile(pat, "*CROSS, two families\n0, 0,0, 0,1\n90, 0,0, 0,1, 0.5,-0.25\n*FILLED\n");
    const NodeId ip = s.g.add("draft.pattern.import");
    s.g.setValue(ip, "File", {Value::text(pat)});
    s.run();
    CHECK(s.out(ip).size() == 2 && s.text(ip, 1, 0) == "CROSS");
    const auto pat2 = (scratchDir() / "again.pat").string();
    const NodeId ep = s.g.add("draft.pattern.export");
    s.g.connect(ip, "Patterns", ep, "Patterns");
    s.g.setValue(ep, "File", {Value::text(pat2)});
    s.g.setValue(ep, "Write", {Value::boolean(true)});
    const NodeId ip2 = s.g.add("draft.pattern.import");
    s.g.setValue(ip2, "File", {Value::text(pat2)});
    s.run();
    s.g.markDirty(ip2);  // read after it was written
    s.run();
    CHECK(near(s.num(ep, 1), 2) && s.out(ip2).size() == 2);
    if (s.out(ip2).size() == 2) {
        const auto* p = ON_HatchPattern::Cast(model::contentOf(s.out(ip2)[0])->payload.get());
        CHECK(p && p->HatchLineCount() == 2 && p->HatchLine(1)->DashCount() == 2);
    }
}

TEST(model_inputs_7_evolutionary_solver)
{
    // Two sliders move a point; its distance to (3, 7) is the fitness. Both methods find near 0.
    for (bool annealing : {false, true}) {
        Session s;
        const NodeId sx = s.g.add("slider");
        const NodeId sy = s.g.add("slider");
        for (NodeId id : {sx, sy}) {
            s.g.setValue(id, "Min", {Value::number(-10)});
            s.g.setValue(id, "Max", {Value::number(10)});
            s.g.setValue(id, "Value", {Value::number(-9)});
        }
        const NodeId pt = s.g.add("point");
        s.g.connect(sx, "Value", pt, "X");
        s.g.connect(sy, "Value", pt, "Y");
        const NodeId target = s.g.add("point");
        s.g.setValue(target, "X", {Value::number(3)});
        s.g.setValue(target, "Y", {Value::number(7)});
        const NodeId dist = s.g.add("vec.distance");
        s.g.connect(pt, "Point", dist, "A");
        s.g.connect(target, "Point", dist, "B");
        const NodeId list = s.g.add("list");
        s.g.connect(sx, "Value", list, "A");
        s.g.connect(sy, "Value", list, "B");
        const NodeId solver = s.g.add("solver.evolve");
        s.g.connect(list, "List", solver, "Genome");
        s.g.connect(dist, "Distance", solver, "Fitness");
        s.run();
        std::string why;
        const auto genes = evolve::solverGenes(s.g, solver, &why);
        CHECK(genes.size() == 2 && genes[0].node == sx && near(genes[0].min, -10) && near(genes[1].max, 10));
        evolve::Settings set;
        set.annealing = annealing;
        set.population = annealing ? 20 : 40;
        set.generations = annealing ? 120 : 60;
        set.seed = 7;
        Graph work = s.g;
        auto fitness = evolve::graphFitness(work, solver, genes, s.ctx);
        int reported = 0;
        const evolve::Record r = evolve::run(set, genes, fitness, [&](int, const evolve::Record&) { return ++reported > 0; });
        CHECK(!r.top.empty() && r.top[0].fitness < 0.1);
        CHECK(int(r.best.size()) == reported && r.evaluations > 10);
        for (size_t i = 1; i < r.best.size(); ++i) CHECK(r.best[i] <= r.best[i - 1] + 1e-12);  // the best never gets worse
        // Restore: the sliders take the best genome, the graph computes it.
        evolve::setGenes(s.g, genes, r.top[0].genes);
        s.run();
        CHECK(near(s.num(dist), r.top[0].fitness, 1e-9));
        CHECK(near(evolve::fitnessOf(s.g, solver).value_or(99), r.top[0].fitness, 1e-9));
        // The record kept in props and read back.
        std::map<std::string, std::string> props;
        evolve::recordToProps(r, props);
        set.toProps(props);
        for (const auto& [k, v] : props) s.g.setProp(solver, k, v);
        const evolve::Record back = evolve::recordFromProps(*s.g.node(solver));
        CHECK(back.top.size() == r.top.size() && near(back.top[0].fitness, r.top[0].fitness, 1e-8) && back.best.size() == r.best.size());
        CHECK(evolve::Settings::fromProps(*s.g.node(solver)).annealing == annealing);
        // A 2-gene landscape.
        const auto land = evolve::landscape(genes, 5, fitness, {0, 0});
        CHECK(land.size() == 25 && near(land[0], ON_3dPoint(-10, -10, 0).DistanceTo(ON_3dPoint(3, 7, 0)), 1e-9));
    }
    // Gene pools are genes too; whole-number genes stay whole; a stop ends early.
    Session s;
    const NodeId gp = s.g.add("input.genepool");
    s.g.setProp(gp, "genes.count", "3");
    s.g.setProp(gp, "genes.min", "0");
    s.g.setProp(gp, "genes.max", "20");
    s.g.setProp(gp, "genes.decimals", "0");
    const NodeId sum = s.g.add("math.sum");
    s.g.connect(gp, "Genes", sum, "Numbers");
    const NodeId solver = s.g.add("solver.evolve");
    s.g.connect(gp, "Genes", solver, "Genome");
    s.g.connect(sum, "Sum", solver, "Fitness");
    s.run();
    const auto genes = evolve::solverGenes(s.g, solver);
    CHECK(genes.size() == 3 && genes[2].index == 2 && genes[0].decimals == 0);
    evolve::Settings set;
    set.maximize = true;
    set.generations = 200;
    set.target = 60;
    Graph work = s.g;
    auto fitness = evolve::graphFitness(work, solver, genes, s.ctx);
    const auto r = evolve::run(set, genes, fitness);
    CHECK(!r.top.empty() && near(r.top[0].fitness, 60) && int(r.best.size()) < 200);
    for (double v : r.top[0].genes) CHECK(near(v, std::round(v)));
    const auto stopped = evolve::run(set, genes, fitness, [](int g, const evolve::Record&) { return g < 2; });
    CHECK(stopped.stopped && stopped.best.size() == 3);
    // No genome: a reason.
    const NodeId lone = s.g.add("solver.evolve");
    std::string why;
    CHECK(evolve::solverGenes(s.g, lone, &why).empty() && !why.empty());
}

TEST(model_inputs_8_context_and_player)
{
    Session s;
    const NodeId c = s.g.add("crv.circle");
    const NodeId cb = s.g.add("ctx.bake");
    s.g.connect(c, "Circle", cb, "Content");
    const NodeId cp = s.g.add("ctx.print");
    s.g.setValue(cp, "Text", {Value::text("done")});
    s.run();
    CHECK(playerBakes(*s.g.node(cb)) && !playerBakes(*s.g.node(c)));
    const auto outs = playerOutputs(s.g);
    CHECK(outs.size() == 1 && outs[0] == cb);
    CHECK(s.text(cp) == "done");
}
