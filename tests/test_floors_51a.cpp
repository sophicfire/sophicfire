// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51A (docs/commands/batch51_light_bim.md, "51A 切片楼层"): floors cut out of masses. A box gives its plan on every
// floor; a courtyard is a hole; a sloped roof gives a low part worked out exactly; a mass in two legs gives two slabs
// on its lower floors and one above; floors follow the mass and the storey heights at the end of an undo step (and say
// which areas changed); a level the mass no longer reaches loses its slab; dividing lines make rooms; meshes and SubD
// cut like polysurfaces; the node gives the same numbers.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/History.h"
#include "core/Sketch1001.h"
#include "core/SketchModel.h"
#include "core/SubD.h"
#include "core/ToolsFiles.h"
#include "core/arch/ArchObject.h"
#include "core/arch/Floors.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/Json.h"
#include "testing.h"

namespace {

namespace fl = dn::arch::floors;

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
bool near(double a, double b, double t) { return std::abs(a - b) <= t; }
constexpr double M2 = 1e6;  // mm2 in a m2

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& s) { said.push_back(s); });
        player.onMessage([this](const std::string& s) { said.push_back(s); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        dn::setHistoryMessages([this](const std::string& s) { said.push_back(s); });
        // The remembered options as they start (another test may have changed them).
        player.play(dn::commandFileLines("FloorsFromMass First=4500 Typical=3600 Cut=1200 Headroom=2200 Thickness=200 Escape"), "reset");
        said.clear();
    }
    ~Session() { dn::setHistoryMessages(nullptr); }
    std::string line(const std::string& text)
    {
        const size_t from = said.size();
        player.play(dn::commandFileLines(text), "test");
        std::string out;
        for (size_t i = from; i < said.size(); ++i) out += said[i] + "\n";
        if (std::getenv("DN51A_VERBOSE")) std::printf("> %s\n%s", text.c_str(), out.c_str()), std::fflush(stdout);
        return out;
    }
    dn::ObjectId add(const ON_Geometry& g)
    {
        doc.beginUndo("add");
        const dn::ObjectId id = doc.add(g);
        doc.endUndo();
        return id;
    }
};

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

// A prism: a profile in the x = 0 plane (y, z) pushed along x by `len`.
std::unique_ptr<ON_Brep> sideProfile(const std::vector<ON_2dPoint>& yz, double len)
{
    dn::SketchModel sm(0.001);
    std::vector<ON_3dPoint> pts;
    for (const auto& q : yz) pts.push_back(P(0, q.x, q.y));
    dn::s1001::addPrism(sm, pts, ON_3dVector(len, 0, 0));
    return sm.toBrep();
}

std::unique_ptr<ON_Brep> plan(const std::vector<ON_3dPoint>& outline, const std::vector<std::vector<ON_3dPoint>>& holes, double h)
{
    dn::SketchModel sm(0.001);
    dn::s1001::addPrism(sm, outline, ON_3dVector(0, 0, h), holes);
    return sm.toBrep();
}

std::vector<fl::FloorArea> floorsOn(const dn::Document& doc, const std::string& level)
{
    std::vector<fl::FloorArea> out;
    for (const auto& f : fl::floorAreas(doc))
        if (f.levelName == level) out.push_back(f);
    return out;
}

int count(const dn::Document& doc, dn::arch::Kind k)
{
    int n = 0;
    for (const auto& o : doc.objects()) n += dn::arch::kindOf(o) == k ? 1 : 0;
    return n;
}

dn::ObjectId levelNamed(const dn::Document& doc, const std::string& name)
{
    for (const auto& o : doc.objects())
        if (dn::arch::kindOf(o) == dn::arch::Kind::Level && o.name == name) return o.id;
    return 0;
}

}  // namespace

TEST(floors_51a_box_every_floor)
{
    Session s;
    const auto b = box(0, 0, 0, 30000, 20000, 40000);
    const dn::ObjectId id = s.add(*b);
    s.doc.setSelection({id});
    const std::string said = s.line("FloorsFromMass");
    CHECK(has(said, "FloorsFromMass:"));
    // Levels 0, 4.5, 8.1 ... while the cut (1.2 m up) stays inside: 0 + 4.5 + 3.6 k + 1.2 < 40 -> 11 levels (to 36.9).
    const auto all = fl::floorAreas(s.doc);
    CHECK(all.size() == 11);
    CHECK(count(s.doc, dn::arch::Kind::Level) == 11);
    for (const auto& f : all) {
        CHECK(near(f.counted, 600 * M2, 1));
        CHECK(near(f.lowArea, 0, 1e-6));
        CHECK(near(f.perimeter, 100000, 1e-3));
    }
    CHECK(all.size() > 1 && all[0].levelName == "1F" && near(all[1].elevation, 4500, 1e-9));
    // The top floor (36.9): 3.1 m below the roof, a full floor.
    const auto j = fl::floorAreasJson(s.doc);
    CHECK(near(j.num("total_m2"), 6600, 1e-3));
    // The slab is a 35A slab, made: its top at its level, 200 thick.
    const dn::Object* sl = s.doc.find(all[1].slab);
    CHECK(sl && ON_Brep::Cast(sl->geometry.get()));
    if (sl) {
        const ON_BoundingBox bb = sl->geometry->BoundingBox();
        CHECK(near(bb.m_max.z, 4500, 1e-6) && near(bb.m_min.z, 4300, 1e-6));
    }
}

TEST(floors_51a_courtyard_and_two_masses)
{
    Session s;
    // A ring building (40 x 40 with a 20 x 20 courtyard) and a separate tower: one level, two pieces.
    const auto ring = plan({P(0, 0), P(40000, 0), P(40000, 40000), P(0, 40000)}, {{P(10000, 10000), P(10000, 30000), P(30000, 30000), P(30000, 10000)}}, 12000);
    const auto tower = box(60000, 0, 0, 70000, 10000, 20000);
    const dn::ObjectId a = s.add(*ring), b = s.add(*tower);
    s.doc.setSelection({a, b});
    const std::string said = s.line("FloorsFromMass Levels=New First=4000 Typical=4000 Count=4 Enter");
    CHECK(has(said, "slabs"));
    const auto f1 = floorsOn(s.doc, "1F");
    CHECK(f1.size() == 2);
    double total = 0;
    for (const auto& f : f1) total += f.counted;
    CHECK(near(total, (1600 - 400 + 100) * M2, 10));
    // 4F (12 m) is above the ring (12 m high: cut at 13.2): the tower only.
    CHECK(floorsOn(s.doc, "4F").size() == 1);
    // The ring's slab has its courtyard as a hole.
    for (const auto& f : f1)
        if (f.counted > 1000 * M2) {
            const auto d = dn::arch::dataOf(*s.doc.find(f.slab));
            CHECK(d && d->params.get("loops") && d->params.get("loops")->items.size() == 2);
        }
}

TEST(floors_51a_sloped_roof_low_part)
{
    Session s;
    // A shed: 20 m long (x), 10 m deep (y); its roof from 1.5 m at y = 0 to 6 m at y = 10.
    const auto shed = sideProfile({ON_2dPoint(0, 0), ON_2dPoint(10000, 0), ON_2dPoint(10000, 6000), ON_2dPoint(0, 1500)}, 20000);
    const dn::ObjectId id = s.add(*shed);
    s.doc.setSelection({id});
    s.line("FloorsFromMass Levels=New First=3000 Count=1 Enter");
    const auto f = floorsOn(s.doc, "1F");
    CHECK(f.size() == 1);
    if (f.empty()) return;
    // Clear height 2.2 m at y = (2.2 - 1.5) / 4.5 * 10 m: the low strip 20 x 1.556 m. The cut at 1.2 m holds it all.
    const double lowDepth = 700.0 / 4500.0 * 10000;
    CHECK(near(f[0].area, 200 * M2, 10));
    CHECK(near(f[0].lowArea, 20000 * lowDepth, 2000));
    CHECK(near(f[0].counted, 200 * M2 - 20000 * lowDepth, 2000));
    // Drawn in a light tone: a plain mesh kept with the slab.
    int marks = 0;
    for (const auto& o : s.doc.objects()) {
        ON_wString v;
        if (o.geometry && o.geometry->GetUserString(L"sophicfire.low_headroom_of", v)) ++marks;
    }
    CHECK(marks == 1);
}

TEST(floors_51a_two_legs_two_slabs)
{
    Session s;
    // An arch: two 10 m legs 20 m apart, joined above 16 m (to 24 m).
    const auto arch = sideProfile({ON_2dPoint(0, 0), ON_2dPoint(10000, 0), ON_2dPoint(10000, 16000), ON_2dPoint(30000, 16000), ON_2dPoint(30000, 0),
                                   ON_2dPoint(40000, 0), ON_2dPoint(40000, 24000), ON_2dPoint(0, 24000)},
                                  15000);
    const dn::ObjectId id = s.add(*arch);
    s.doc.setSelection({id});
    s.line("FloorsFromMass Levels=New First=4000 Typical=4000 Enter");
    CHECK(floorsOn(s.doc, "1F").size() == 2);
    CHECK(floorsOn(s.doc, "4F").size() == 2);   // 12 m, cut at 13.2: still two legs
    CHECK(floorsOn(s.doc, "5F").size() == 1);   // 16 m: the bridge
    CHECK(floorsOn(s.doc, "6F").size() == 1);
    CHECK(near(floorsOn(s.doc, "5F")[0].counted, 600 * M2, 10));
}

TEST(floors_51a_live_mass_and_storeys)
{
    Session s;
    const auto b = box(0, 0, 0, 30000, 20000, 20000);
    const dn::ObjectId id = s.add(*b);
    s.doc.setSelection({id});
    s.line("FloorsFromMass Levels=New First=4000 Typical=4000 Enter");
    CHECK(fl::floorAreas(s.doc).size() == 5);  // 0, 4, 8, 12, 16
    // The mass made narrower above 10 m (a setback): floors 12 and 16 follow, the others stay.
    const auto stepped = sideProfile({ON_2dPoint(0, 0), ON_2dPoint(20000, 0), ON_2dPoint(20000, 10000), ON_2dPoint(10000, 10000), ON_2dPoint(10000, 20000), ON_2dPoint(0, 20000)}, 30000);
    s.said.clear();
    s.doc.beginUndo("narrower");
    s.doc.replace(id, *stepped);
    s.doc.endUndo();
    std::string msgs;
    for (const auto& m : s.said) msgs += m + "\n";
    CHECK(has(msgs, "Floor areas changed"));
    CHECK(has(msgs, "4F 600.0 -> 300.0 m2 (-300.0)"));
    CHECK(!has(msgs, "1F 600"));
    CHECK(near(floorsOn(s.doc, "4F")[0].counted, 300 * M2, 10));
    CHECK(near(floorsOn(s.doc, "1F")[0].counted, 600 * M2, 10));
    // Undo: back as it was.
    s.doc.undo();
    CHECK(near(floorsOn(s.doc, "4F")[0].counted, 600 * M2, 10));
    // A storey made higher: the levels above move, the top floor's cut (16 + 1 -> 17 + 1.2) leaves the 20 m mass?
    // 1F 4 m -> 6 m: 5F at 18 m, cut at 19.2 m: still inside. One more metre and it is out.
    s.said.clear();
    s.doc.beginUndo("storey");
    dn::arch::Report rep;
    CHECK(dn::arch::setParams(s.doc, levelNamed(s.doc, "1F"), *dn::json::parse("{\"storey_height\": 7000}"), nullptr, &rep));
    s.doc.endUndo();
    msgs = rep.summary();
    CHECK(floorsOn(s.doc, "5F").empty());  // 19 m, cut at 20.2: nothing; its slab went
    CHECK(has(msgs, "gives nothing on 5F"));
    if (!has(msgs, "gives nothing on 5F")) std::printf("    said: %s\n", msgs.c_str());
    CHECK(fl::floorAreas(s.doc).size() == 4);
    // Slabs sit on their levels' new heights.
    const auto f2 = floorsOn(s.doc, "2F");
    CHECK(f2.size() == 1 && near(f2[0].elevation, 7000, 1e-9));
    if (!f2.empty()) CHECK(near(s.doc.find(f2[0].slab)->geometry->BoundingBox().m_max.z, 7000, 1e-6));
}

TEST(floors_51a_rooms_by_dividers)
{
    Session s;
    const auto b = box(0, 0, 0, 30000, 20000, 8000);
    const dn::ObjectId id = s.add(*b);
    ON_LineCurve split(P(12000, -1000), P(12000, 21000));
    const dn::ObjectId line = s.add(split);
    s.doc.setSelection({id, line});
    const std::string said = s.line("FloorsFromMass Levels=New First=4000 Typical=4000 Use=office Enter");
    CHECK(has(said, "rooms"));
    const auto rooms = dn::arch::roomOutlines(s.doc);
    CHECK(rooms.size() == 4);  // two floors, two rooms each
    double sum = 0;
    for (const auto& [rid, outline] : rooms) {
        double a = 0;
        for (size_t k = 0; k < outline.size(); ++k) a += outline[k].x * outline[(k + 1) % outline.size()].y - outline[(k + 1) % outline.size()].x * outline[k].y;
        sum += std::abs(a) / 2;
        const auto d = dn::arch::dataOf(*s.doc.find(rid));
        CHECK(d && d->params.str("use") == "office");
    }
    CHECK(near(sum, 2 * 600 * M2, 10));
    // Moving the dividing line moves the rooms' edge at the step's end.
    s.doc.beginUndo("move line");
    ON_LineCurve moved(P(15000, -1000), P(15000, 21000));
    s.doc.replace(line, moved);
    s.doc.endUndo();
    bool half = false;
    for (const auto& [rid, outline] : dn::arch::roomOutlines(s.doc)) {
        const dn::Object* o = s.doc.find(rid);
        const auto d = o ? dn::arch::dataOf(*o) : std::nullopt;
        if (d && near(d->facts.num("area"), 300 * M2, 10)) half = true;
    }
    CHECK(half);
}

TEST(floors_51a_mesh_and_subd)
{
    // A mesh box and a SubD box cut like the polysurface (the SubD's smooth surface lies inside its net).
    ON_Mesh mesh;
    {
        const ON_3dPoint c[8] = {P(0, 0, 0), P(20000, 0, 0), P(20000, 10000, 0), P(0, 10000, 0), P(0, 0, 10000), P(20000, 0, 10000), P(20000, 10000, 10000), P(0, 10000, 10000)};
        for (const auto& q : c) mesh.SetVertex(mesh.VertexCount(), q);
        const int f[6][4] = {{3, 2, 1, 0}, {4, 5, 6, 7}, {0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}};
        for (const auto& q : f) mesh.SetQuad(mesh.FaceCount(), q[0], q[1], q[2], q[3]);
    }
    const fl::CutSettings cs;
    const fl::FloorCut fm = fl::cutFloor({&mesh}, 0, 4000, cs, 0.001);
    CHECK(fm.pieces.size() == 1 && near(fm.pieces[0].area, 200 * M2, 1));
    std::string why;
    auto sd = dn::subdFromMesh(mesh, false, &why);
    CHECK(sd != nullptr);
    if (sd) {
        const fl::FloorCut fs = fl::cutFloor({sd.get()}, 3000, 7000, cs, 0.001);
        CHECK(fs.pieces.size() == 1);
        if (!fs.pieces.empty()) CHECK(fs.pieces[0].area > 50 * M2 && fs.pieces[0].area < 200 * M2);
    }
}

TEST(floors_51a_twisted_loft_and_node)
{
    // A square tower turned 60 degrees over 48 m (ruled between rotated squares): every floor the same area, the slab
    // turned with it.
    dn::SketchModel sm(0.001);
    std::vector<ON_3dPoint> pts;
    (void)pts;
    // Built as a mesh: 24 rings of 4 corners.
    ON_Mesh m;
    const int rings = 25;
    for (int k = 0; k < rings; ++k) {
        const double z = 48000.0 * k / (rings - 1), a = ON_PI / 3 * k / (rings - 1);
        for (int c = 0; c < 4; ++c) {
            const double t = a + c * ON_PI / 2 + ON_PI / 4;
            m.SetVertex(m.VertexCount(), P(15000 * std::sqrt(2.0) * std::cos(t), 15000 * std::sqrt(2.0) * std::sin(t), z));
        }
    }
    for (int k = 0; k + 1 < rings; ++k)
        for (int c = 0; c < 4; ++c) m.SetTriangle(m.FaceCount(), 4 * k + c, 4 * k + (c + 1) % 4, 4 * (k + 1) + (c + 1) % 4), m.SetTriangle(m.FaceCount(), 4 * k + c, 4 * (k + 1) + (c + 1) % 4, 4 * (k + 1) + c);
    m.SetQuad(m.FaceCount(), 3, 2, 1, 0);
    const int t0 = 4 * (rings - 1);
    m.SetQuad(m.FaceCount(), t0, t0 + 1, t0 + 2, t0 + 3);
    const fl::CutSettings cs;
    for (double z : {0.0, 12000.0, 30000.0}) {
        const fl::FloorCut fc = fl::cutFloor({&m}, z, z + 4000, cs, 0.001);
        CHECK(fc.pieces.size() == 1);
        // A ruled twist between squares bulges in a little at mid-span; within 3 percent.
        if (!fc.pieces.empty()) CHECK(near(fc.pieces[0].area, 900 * M2, 27 * M2));
    }
    // The node: the same floors.
    dn::Document model;
    dn::nodes::Graph g;
    const dn::nodes::NodeId n = g.add("arch.floors");
    std::shared_ptr<const ON_Geometry> mg(new ON_Mesh(m));
    CHECK(g.setValue(n, "Masses", dn::nodes::Data{dn::nodes::Value::geometry(mg)}));
    CHECK(g.setValue(n, "First", dn::nodes::Data{dn::nodes::Value::number(4000)}));
    CHECK(g.setValue(n, "Typical", dn::nodes::Data{dn::nodes::Value::number(4000)}));
    dn::nodes::EvalContext ctx;
    ctx.model = &model;
    dn::nodes::Evaluator ev(g);
    ev.runAll(ctx);
    const auto* st = g.state(n);
    CHECK(st && st->error.empty());
    if (!st || !st->error.empty()) {
        if (st) std::printf("    %s\n", st->error.c_str());
        return;
    }
    // 0, 4 ... 44 m: 12 floors (the cut at 45.2 m is inside the 48 m tower).
    CHECK(st->outputs[2].size() == 12);
    CHECK(st->outputs[5].size() == 12);
    CHECK(st->outputs[6].empty());
}

TEST(floors_51a_nothing_and_refusals)
{
    Session s;
    // A curve alone: refused, nothing made.
    ON_LineCurve c(P(0, 0), P(1000, 0));
    const dn::ObjectId lid = s.add(c);
    s.doc.setSelection({lid});
    std::string said = s.line("FloorsFromMass Enter Escape");
    CHECK(has(said, "select one or more closed masses"));
    // Levels below and above the mass: reported, no empty slabs.
    const auto b = box(0, 0, 10000, 10000, 10000, 14000);
    const dn::ObjectId id = s.add(*b);
    s.doc.beginUndo("levels");
    dn::arch::addLevels(s.doc, 5, 0, 4000);
    s.doc.endUndo();
    s.doc.setSelection({id});
    said = s.line("FloorsFromMass");
    CHECK(has(said, "Nothing on:"));
    CHECK(fl::floorAreas(s.doc).size() == 1);  // the level at 12 m (cut 13.2): the only one inside
}

TEST(floors_51a_dome_hall)
{
    // A dome (a sphere's upper half above the ground level) with a line across: every floor's edge is low, the floors
    // split in two rooms each.
    Session s;
    ON_Sphere sp(P(0, 0, 0), 12000);
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(sp));
    const dn::ObjectId id = s.add(*b);
    ON_LineCurve split(P(0, -14000), P(0, 14000));
    const dn::ObjectId line = s.add(split);
    s.doc.setSelection({id, line});
    const std::string said = s.line("FloorsFromMass Levels=New Ground=0 First=5000 Typical=4000 Use=hall Enter");
    CHECK(has(said, "under 2.2"));
    const auto all = fl::floorAreas(s.doc);
    CHECK(all.size() == 3);  // 0, 5, 9 m (13 m would leave no headroom under the 12 m top)
    for (const auto& f : all) CHECK(f.lowArea > 0);
    // Ground floor: cut at 1.2 m (r 11.94 m), full height inside r 11.79 m (2.2 m): low ring 11.2 m2.
    if (!all.empty()) {
        const double r1 = std::sqrt(144.0 - 1.44), r2 = std::sqrt(144.0 - 4.84);
        CHECK(near(all[0].area, ON_PI * r1 * r1 * M2, 0.5 * M2));
        CHECK(near(all[0].lowArea, ON_PI * (r1 * r1 - r2 * r2) * M2, 0.5 * M2));
    }
    CHECK(dn::arch::roomOutlines(s.doc).size() == 6);
}
