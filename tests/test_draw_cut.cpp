// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card DCUT (docs/commands/draw_cut.md): DrawCut, the Boolean modifier layer, EditCutters, ApplyCutters, ExtractCutter.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DrawCut.h"
#include "core/File3dm.h"
#include "core/Measure.h"
#include "core/Modifiers.h"
#include "core/ObjectInfo.h"
#include "core/PartNames.h"
#include "core/Picking.h"  // card 58A
#include "core/SketchInfer.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"  // card 56A

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        player.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
        if (std::getenv("DN_DEBUG_DCUT")) run.setInputObserver([](const std::string& m) { std::printf("    input: %s\n", m.c_str()); });
    }
    // A whole line ("DrawCut Face=top ...") is played as run_command plays it; single words are typed.
    void line(const std::string& text) { player.play(dn::commandFileLines(text), "test"); }
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) {
            if (t.find(' ') != std::string::npos) line(t);
            else run.typed(t);
        }
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    dn::ObjectId box(double x0, double y0, double x1, double y1, double h)
    {
        type({"Box", num(x0) + "," + num(y0), num(x1) + "," + num(y1), num(h)});
        return last();
    }
    void select(dn::ObjectId id) { doc.setSelection({id}); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
    static std::string num(double v)
    {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.15g", v);
        return buf;
    }
    // A command line run on `id` selected (cleared said first).
    void cut(dn::ObjectId id, const std::string& line)
    {
        said.clear();
        select(id);
        this->line(line);
    }
};

std::unique_ptr<ON_Brep> brepOf(const ON_Geometry* g)
{
    if (!g) return nullptr;
    if (auto* b = ON_Brep::Cast(g)) return std::make_unique<ON_Brep>(*b);
    if (auto* e = ON_Extrusion::Cast(g)) return std::unique_ptr<ON_Brep>(e->BrepForm());
    return nullptr;
}

double volume(const dn::Document& doc, dn::ObjectId id)
{
    const dn::Object* o = doc.find(id);
    if (!o) return -1;
    if (auto* m = ON_Mesh::Cast(o->geometry.get())) return std::abs(dn::meshVolume(*m));
    auto b = brepOf(o->geometry.get());
    return b ? std::abs(dn::brepVolume(*b).value) : -1;
}

bool solid(const dn::Document& doc, dn::ObjectId id)
{
    auto b = brepOf(doc.find(id)->geometry.get());
    return b && b->IsSolid() && b->IsValid();
}

int faces(const dn::Document& doc, dn::ObjectId id)
{
    auto b = brepOf(doc.find(id)->geometry.get());
    return b ? b->m_F.Count() : -1;
}

bool near(double a, double b, double e = 1e-3) { return std::abs(a - b) <= e * std::max(1.0, std::abs(b)); }

int booleanLayers(const dn::Object& o)
{
    int n = 0;
    if (o.modifiers)
        for (const dn::Modifier& m : o.modifiers->layers) n += m.kind == dn::ModKind::Boolean;
    return n;
}

dn::ObjectId cutterOf(const dn::Document& doc, dn::ObjectId target)
{
    auto cs = dn::cuttersOf(doc, target);
    return cs.empty() ? 0 : cs.back();
}

std::vector<std::string> aliases(const dn::Document& doc, dn::ObjectId id)
{
    std::vector<std::string> out;
    const dn::Object* o = doc.find(id);
    if (!o || !o->partNames) return out;
    for (const auto& f : o->partNames->faces) out.push_back(f.alias);
    return out;
}

bool hasAlias(const std::vector<std::string>& a, const std::string& n) { return std::find(a.begin(), a.end(), n) != a.end(); }

}  // namespace

// 1: a pocket 20 x 10 x 5 in the top of a 100 box: 1000 less, its faces named.
TEST(dcut_1_pocket_volume_and_names)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Mode=Cut Shape=Rect Face=top Center=0,0 Size=20,10 Depth=5");
    CHECK(near(1e6 - volume(s.doc, b), 1000));
    CHECK(solid(s.doc, b));
    const auto a = aliases(s.doc, b);
    CHECK(hasAlias(a, "cut1.floor"));
    int walls = 0;
    for (const auto& n : a) walls += n.rfind("cut1.wall.", 0) == 0;
    CHECK(walls == 4);
    CHECK(hasAlias(a, "cut1.wall.n") && hasAlias(a, "cut1.wall.s") && hasAlias(a, "cut1.wall.e") && hasAlias(a, "cut1.wall.w"));
    CHECK(booleanLayers(*s.doc.find(b)) == 1);
    const dn::ObjectId c = cutterOf(s.doc, b);
    CHECK(c != 0);
    CHECK(c != 0 && s.doc.layers()[size_t(s.doc.find(c)->layer)].name == "Cutters");
    CHECK(s.saidText("cut1.floor"));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 2: through: 20 x 10 x 100 less.
TEST(dcut_2_through)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=Through");
    CHECK(near(1e6 - volume(s.doc, b), 20000));
    CHECK(solid(s.doc, b));
    if (testing::failed) std::printf("volume %g active %d prompt %s\n%s\n", volume(s.doc, b), int(s.run.active()), s.run.prompt().text.c_str(), s.said.c_str());
}

// 3 and 15: Join a 10 x 10 x 5 block on top: one closed solid, 500 more, no seam (its bottom lies on the top face).
TEST(dcut_3_join_flush_on_top)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Mode=Join Face=top Center=0,0 Size=10,10 Depth=5");
    CHECK(near(volume(s.doc, b) - 1e6, 500));
    CHECK(solid(s.doc, b));
    auto br = brepOf(s.doc.find(b)->geometry.get());
    CHECK(br && br->m_F.Count() == 11);  // 6 + 4 walls + top
    const auto a = aliases(s.doc, b);
    CHECK(hasAlias(a, "cut1.top"));
}

// 15: a strip cut flush along a side (the cutter's walls lie in the box's faces): closed, no slivers.
TEST(dcut_15_coplanar_strip)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Corner=-50,-50 Size=10,100 Depth=5");
    CHECK(near(1e6 - volume(s.doc, b), 5000));
    CHECK(solid(s.doc, b));
    CHECK(faces(s.doc, b) == 8);  // a step: 6 + the floor + the step's wall
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 4: Slice: two objects whose volumes add up; a change of the cutter changes both.
TEST(dcut_4_slice_live)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Mode=Slice Face=top Center=0,0 Size=20,20 Depth=10");
    const size_t n = s.doc.objects().size();
    CHECK(n == 3);  // the box, its cutter, the piece
    dn::ObjectId piece = 0;
    for (const auto& o : s.doc.objects())
        if (o.name.find(".slice") != std::string::npos) piece = o.id;
    CHECK(piece != 0);
    CHECK(near(volume(s.doc, b) + volume(s.doc, piece), 1e6, 1e-7));
    CHECK(near(volume(s.doc, piece), 4000));
    const auto c = cutterOf(s.doc, b);
    s.select(c);
    s.type({"EditCutters Depth=20"});
    CHECK(near(volume(s.doc, piece), 8000));
    CHECK(near(1e6 - volume(s.doc, b), 8000));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 5: Inset on a cylinder's side: a ring slot and a plate pressed in by Thickness, both closed.
TEST(dcut_5_inset_on_cylinder)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "40", "100"});
    const auto c = s.last();
    s.cut(c, "DrawCut Mode=Inset Shape=Rect Center=40,0,50 Size=20,30 Thickness=2");
    dn::ObjectId plate = 0;
    for (const auto& o : s.doc.objects())
        if (o.name.find(".inset") != std::string::npos) plate = o.id;
    CHECK(plate != 0);
    CHECK(solid(s.doc, c));
    if (plate) CHECK(solid(s.doc, plate));
    const double vc = volume(s.doc, c);
    CHECK(vc < ON_PI * 1600 * 100);
    if (plate) {
        // The plate sits pressed in by 2: its outer corners (18 wide after the gap of 1 each side) on the cylinder moved
        // 2 in: x = sqrt(40^2 - 9^2) - 2.
        auto pbrep = brepOf(s.doc.find(plate)->geometry.get());
        double xmax = -1e300;
        for (int v = 0; pbrep && v < pbrep->m_V.Count(); ++v) xmax = std::max(xmax, pbrep->m_V[v].point.x);
        CHECK(xmax < 38 + 1e-3 && xmax > std::sqrt(1600.0 - 81) - 2 - 1e-3);  // 38 when the seam crosses it
        if (testing::failed) std::printf("plate vertices' max x %g\n", xmax);
    }
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 6: Knife: the volume stays, faces are added along the outline.
TEST(dcut_6_knife)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    const int f0 = faces(s.doc, b);
    s.cut(b, "DrawCut Mode=Knife Face=top Center=0,0 Size=20,10");
    CHECK(near(1e6 - volume(s.doc, b), 0, 1e-1));
    CHECK(faces(s.doc, b) > f0);
    CHECK(solid(s.doc, b));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// Card 58A: Knife's scored lines show in Technical (its lines are the creases and boundaries: the score joins two
// pieces of one flat face, which it left out as a smooth join). Fillets' smooth joins stay out: test_batch39g2,
// test_display_modes_more.
TEST(dcut_6_knife_technical_58a)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    const auto before = dn::cachedCreaseEdges(s.doc.find(b)->geometry)->size();
    s.cut(b, "DrawCut Mode=Knife Face=top Center=50,50 Size=20,10");
    const auto& g = s.doc.find(b)->geometry;
    const auto creases = dn::cachedCreaseEdges(g)->size(), all = dn::cachedEdges(g)->size(), joins = dn::cachedSmoothJoinEdges(g)->size();
    std::printf("  box scored: %zu edges, Technical draws %zu (before %zu), smooth joins %zu\n", all, creases, before, joins);
    CHECK(creases == all && creases >= before + 4 && joins == 0);
}

// 7: Array=4,10,X Mirror=X: eight holes, the same on both sides.
TEST(dcut_7_array_mirror)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=5,20 Size=6,6 Depth=5 Array=4,10,X Mirror=X");
    CHECK(near(1e6 - volume(s.doc, b), 8 * 180));
    CHECK(solid(s.doc, b));
    auto br = brepOf(s.doc.find(b)->geometry.get());
    CHECK(br != nullptr);
    if (!br) {
        std::printf("%s\n", s.said.c_str());
        return;
    }
    // The box's top keeps 8 holes: its face has 9 loops.
    int loops = 0;
    for (int f = 0; f < br->m_F.Count(); ++f) loops = std::max(loops, br->m_F[f].LoopCount());
    CHECK(loops == 9);
    // Left and right the same: the box's middle plane x = 50 is a plane of symmetry.
    const ON_BoundingBox bb = br->BoundingBox();
    CHECK(near(bb.Center().x, 50));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 8: live: the cutter moved, the cut follows; undo, redo; saved and read back with its layer and cutter.
TEST(dcut_8_live_move_undo_file)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5");
    const auto c = cutterOf(s.doc, b);
    const ON_BoundingBox before = s.doc.find(b)->geometry->BoundingBox();
    // Moved 30 along x and down 2: the pocket follows (deeper by 2).
    s.select(c);
    s.type({"Move", "0,0,0", "30,0,-2"});
    if (std::getenv("DN_DEBUG_DCUT")) std::printf("after move: removed %g, cutter z %g..%g\n", 1e6 - volume(s.doc, b), s.doc.find(c)->geometry->BoundingBox().m_min.z, s.doc.find(c)->geometry->BoundingBox().m_max.z);
    CHECK(near(1e6 - volume(s.doc, b), 1400));
    CHECK(s.doc.undo());
    CHECK(near(1e6 - volume(s.doc, b), 1000));
    CHECK(s.doc.redo());
    CHECK(near(1e6 - volume(s.doc, b), 1400));
    (void)before;
    // The recipe moved with the cutter: made again at the new place.
    s.select(c);
    s.type({"EditCutters Size=20,20"});
    CHECK(near(1e6 - volume(s.doc, b), 2800));
    const std::string path = (std::filesystem::temp_directory_path() / "dn_dcut_roundtrip.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    dn::ObjectId tb = 0;
    for (const auto& o : back.objects())
        if (booleanLayers(o) == 1) tb = o.id;
    CHECK(tb != 0);
    if (tb) {
        CHECK(near(1e6 - volume(back, tb), 2800));
        CHECK(cutterOf(back, tb) != 0);
        const dn::ObjectId cb = cutterOf(back, tb);
        CHECK(cb && dn::cutSpecOf(*back.find(cb)).has_value());
    }
    std::filesystem::remove(path);
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 9: ApplyCutters: no Boolean layers left, the shape the same.
TEST(dcut_9_apply)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5");
    s.cut(b, "ApplyCutters");
    CHECK(booleanLayers(*s.doc.find(b)) == 0);
    CHECK(!s.doc.find(b)->modifiers || s.doc.find(b)->modifiers->layers.empty());
    CHECK(near(1e6 - volume(s.doc, b), 1000));
    CHECK(s.doc.objects().size() == 2);  // the cutter kept
    s.cut(b, "DrawCut Face=top Center=20,20 Size=10,10 Depth=5 Live=No");
    CHECK(booleanLayers(*s.doc.find(b)) == 0);
    CHECK(near(1e6 - volume(s.doc, b), 1500));
    if (testing::failed) std::printf("removed %g\n%s\n", 1e6 - volume(s.doc, b), s.said.c_str());
}

// 10: ExtractCutter, then the same cut elsewhere.
TEST(dcut_10_extract_and_reuse)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Shape=Circle Face=top Center=0,0 Radius=8 Depth=6");
    const double cutOnce = 1e6 - volume(s.doc, b);
    s.cut(b, "ExtractCutter Layer=m1");
    const auto ex = s.last();
    CHECK(dn::cutSpecOf(*s.doc.find(ex)).has_value());
    const auto b2 = s.box(200, 0, 300, 100, 100);
    s.cut(b2, "DrawCut Face=top Center=0,0 Depth=6 Shape=Custom Curve=#" + std::to_string(ex));
    CHECK(near(1e6 - volume(s.doc, b2), cutOnce, 2e-3));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 11: Repeat: the last cut's settings at a new place.
TEST(dcut_11_repeat)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Shape=Circle Face=top Center=-20,0 Radius=5 Depth=4");
    const double one = 1e6 - volume(s.doc, b);
    s.cut(b, "DrawCut Repeat Face=top Center=20,0");
    CHECK(near(1e6 - volume(s.doc, b), 2 * one, 2e-3));
}

// 12: on a doubly curved face (a sphere) the cutter stands square to the surface where it is drawn.
TEST(dcut_12_curved_surface)
{
    Session s;
    s.type({"Sphere", "0,0,0", "50"});
    const auto sp = s.last();
    const ON_3dVector dir = ON_3dVector(1, 1, 1) / std::sqrt(3.0);
    const ON_3dPoint at = ON_3dPoint::Origin + dir * 50;
    s.cut(sp, "DrawCut Shape=Circle Radius=5 Depth=10 Center=" + Session::num(at.x) + "," + Session::num(at.y) + "," + Session::num(at.z));
    const auto c = cutterOf(s.doc, sp);
    CHECK(c != 0);
    if (c) {
        auto spec = dn::cutSpecOf(*s.doc.find(c));
        CHECK(spec && spec->plane.zaxis * dir > 0.9999);
    }
    CHECK(volume(s.doc, sp) < 4.0 / 3 * ON_PI * 125000 - 700);
    CHECK(solid(s.doc, sp));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 14: a SubD is refused with what to do.
TEST(dcut_14_subd_refused)
{
    Session s;
    s.type({"SubDBox", "0,0,0", "10,10,0", "10"});
    const auto sd = s.last();
    if (ON_SubD::Cast(s.doc.find(sd)->geometry.get())) {
        s.cut(sd, "DrawCut Face=0 Center=0,0,10 Size=2,2 Depth=2");
        CHECK(s.saidText("SubD"));
        CHECK(booleanLayers(*s.doc.find(sd)) == 0);
    }
}

// 16, 17: Angle=30 turns the rectangle; Wedge=0.5 slopes the second half of the floor.
TEST(dcut_16_17_angle_wedge)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Angle=30");
    CHECK(near(1e6 - volume(s.doc, b), 1000));
    const auto c = cutterOf(s.doc, b);
    auto spec = dn::cutSpecOf(*s.doc.find(c));
    std::string why;
    auto outline = dn::cutOutline(*spec, 1e-3, why);
    CHECK(outline != nullptr);
    if (outline) {
        // The first side runs at 30 degrees to the face's x.
        ON_3dPoint p0 = outline->PointAtStart();
        ON_NurbsCurve nc;
        outline->GetNurbForm(nc);
        ON_3dPoint p1;
        nc.GetCV(1, p1);
        ON_3dVector d = p1 - p0;
        d.Unitize();
        const double ang = std::atan2(std::abs(d.y), std::abs(d.x)) * 180 / ON_PI;
        CHECK(std::abs(ang - 30) < 0.01 || std::abs(ang - 60) < 0.01);
    }
    const auto b2 = s.box(200, 0, 300, 100, 100);
    s.cut(b2, "DrawCut Face=top Center=0,0 Size=20,10 Depth=8 Wedge=0.5");
    // The slope ends a hair (1%) past the far wall (DrawCut.cpp, buildCutter): a little more than three quarters.
    CHECK(near(1e6 - volume(s.doc, b2), 20 * 10 * 8 * 0.75, 5e-3));
    CHECK(solid(s.doc, b2));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// 19: six framed slots, both rims rounded: one closed solid.
TEST(dcut_19_array_frame_fillet_both)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=-20,0 Size=5,30 Depth=4 Array=6,8,X Thickness=1 Fillet=0.5 Side=Both");
    CHECK(solid(s.doc, b));
    const double removed = 1e6 - volume(s.doc, b);
    // Six frames 1 wide round 5 x 30 slots (less their rounded corners) 4 deep, near 6 * (150 - 3*28) * 4.
    CHECK(removed > 6 * 4 * (150 - 84) * 0.8 && removed < 6 * 4 * (150 - 84) * 1.2);
    CHECK(faces(s.doc, b) > 6 + 6 * 10);  // walls, floors and rounds
    if (testing::failed) std::printf("%s faces %d removed %g\n", s.said.c_str(), faces(s.doc, b), removed);
}

// Make: only the cutter; a mesh target is cut by the mesh Boolean.
TEST(dcut_make_and_mesh)
{
    Session s;
    s.type({"DrawCut Mode=Make Size=10,10 Depth=5 Center=0,0"});
    CHECK(s.doc.objects().size() == 1);
    if (s.doc.objects().empty()) return;
    CHECK(near(volume(s.doc, s.last()), 500));
    const auto b = s.box(0, 0, 100, 100, 100);
    s.select(b);
    s.type({"Mesh", "Enter"});
    s.doc.clearSelection();
    dn::ObjectId m = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Mesh::Cast(o.geometry.get())) m = o.id;
    if (m) {
        s.cut(m, "DrawCut Size=20,10 Depth=5 Center=50,50,100 Align=CPlane");
        CHECK(near(1e6 - volume(s.doc, m), 1000, 5e-3));
    }
}

// 13 and E: twenty live cuts on one solid; the last cutter made deeper again, timed; a cut on a solid of 1000+ faces.
TEST(dcut_13_speed_twenty_cuts)
{
    Session s;
    const auto b = s.box(0, 0, 200, 200, 50);
    for (int i = 0; i < 20; ++i) {
        const double x = -80 + (i % 5) * 40, y = -60 + (i / 5) * 40;
        s.cut(b, "DrawCut Face=top Center=" + Session::num(x) + "," + Session::num(y) + " Size=10,10 Depth=5");
    }
    CHECK(booleanLayers(*s.doc.find(b)) == 20);
    CHECK(near(200.0 * 200 * 50 - volume(s.doc, b), 20 * 500));
    const auto c = cutterOf(s.doc, b);
    auto spec = *dn::cutSpecOf(*s.doc.find(c));
    double worst = 0, total = 0;
    for (int k = 0; k < 5; ++k) {
        spec.depth = 6 + k;
        s.doc.beginUndo("drag");
        const auto t0 = std::chrono::steady_clock::now();
        std::string why;
        CHECK(dn::rebuildCutter(s.doc, c, spec, &why));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        s.doc.endUndo();
        worst = std::max(worst, ms), total += ms;
    }
    CHECK(near(200.0 * 200 * 50 - volume(s.doc, b), 19 * 500 + 100 * 10));
    std::printf("  dcut: the last of 20 live cuts made deeper: %.1f ms average, %.1f ms worst; faces %d\n", total / 5, worst, faces(s.doc, b));
    // A solid of 1000+ faces (a plate with 20 rows of 10 pockets, 5 faces each, cut for good): one more cut, live.
    Session h;
    const auto big = h.box(0, 0, 400, 400, 40);
    for (int i = 0; i < 20; ++i)
        h.cut(big, "DrawCut Face=top Corner=-190," + Session::num(-190 + i * 19) + " Size=8,8 Depth=4 Array=10,19,X Live=No");
    const int nf = faces(h.doc, big);
    CHECK(nf > 1000);
    const auto t0 = std::chrono::steady_clock::now();
    h.cut(big, "DrawCut Face=top Center=5,5 Size=30,30 Depth=10");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  dcut: one live cut on a solid of %d faces: %.0f ms (faces after: %d)\n", nf, ms, faces(h.doc, big));
    CHECK(solid(h.doc, big));
}

// ---- Card DCUT-2 (docs/commands/draw_cut.md, "DCUT-2"): inference while drawing, drawing past the face, clean faces,
// through cutters only as deep as needed.

namespace {

// The top face of a box (its normal up, highest).
int topFace(const dn::Document& doc, dn::ObjectId id)
{
    auto b = brepOf(doc.find(id)->geometry.get());
    int best = -1;
    double z = -1e300;
    for (int f = 0; b && f < b->m_F.Count(); ++f) {
        ON_Plane pl;
        if (!b->m_F[f].IsPlanar(&pl, 1e-6)) continue;
        if (b->m_F[f].m_bRev) pl.Flip();
        if (pl.zaxis.z > 0.99 && pl.origin.z > z) z = pl.origin.z, best = f;
    }
    return best;
}

void faceClick(Session& s, dn::ObjectId id, int face, const ON_3dPoint& p)
{
    dn::Input in;
    in.kind = dn::Input::Kind::Face;
    in.object = id;
    in.part = face;
    in.point = p;
    s.run.input(in);
}

void enterKey(Session& s) { s.run.input(dn::Input{}); }

void pointClick(Session& s, const ON_3dPoint& p)
{
    dn::Input in;
    in.kind = dn::Input::Kind::Point;
    in.point = p;
    s.run.input(in);
}

int countPrefix(const std::vector<std::string>& a, const std::string& pre)
{
    int n = 0;
    for (const auto& x : a) n += x.rfind(pre, 0) == 0;
    return n;
}

// The faces named for cut N.
std::vector<std::string> cutFaces(const std::vector<std::string>& a, int n)
{
    std::vector<std::string> out;
    const std::string pre = "cut" + std::to_string(n) + ".";
    for (const auto& x : a)
        if (x.rfind(pre, 0) == 0) out.push_back(x);
    return out;
}

void printNames(const std::vector<std::string>& a)
{
    for (const auto& x : a) std::printf(" %s", x.c_str());
    std::printf("\n");
}

}  // namespace

// The inference on its own: an extra direction (along a slanted edge) from the last point, and a guide along it from a
// remembered point meeting the X axis from the last point.
TEST(dcut2_infer_directions)
{
    dn::Document doc;
    dn::InferQuery q;
    q.plane = ON_Plane::World_xy;
    q.pixelSize = [](const ON_3dPoint&) { return 0.1; };
    ON_3dVector d(1, 1, 0);
    d.Unitize();
    q.directions.push_back({d, false, ON_Line(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 10, 0))});
    q.from = ON_3dPoint(0, 0, 0);
    q.own = {*q.from};
    q.cursor = ON_3dPoint(30.2, 29.9, 0);
    auto r = dn::sketchInfer(doc, q);
    CHECK(r.kind == dn::InferKind::Parallel);
    CHECK(r.axis == 3);
    CHECK(std::abs(r.point.x - r.point.y) < 1e-9 && near(r.point.x, 30.05, 1e-6));
    // A remembered point (5, 20): its 45-degree guide meets the X axis from (0, 0) at (-15, 0).
    q.tracked = {ON_3dPoint(5, 20, 0)};
    q.cursor = ON_3dPoint(-15.3, 0.4, 0);
    r = dn::sketchInfer(doc, q);
    CHECK(r.kind == dn::InferKind::AxisX);
    CHECK(near(r.point.x, -15, 1e-9) && std::abs(r.point.y) < 1e-9);
    CHECK(r.guide.has_value() && r.guideAxis == 3);
    // Without the directions Sketch drawing infers as before: no guide there.
    q.directions.clear();
    r = dn::sketchInfer(doc, q);
    CHECK(!r.guide.has_value());
    // Two remembered points (a cutter's corner at (10, 40), a cut's corner at (50, 5)): where the line down from one meets
    // the line across from the other is taken, both guides shown (only with guideCrossings, DrawCut's).
    q.from = ON_3dPoint(80, 80, 0);
    q.own = {*q.from};
    q.tracked = {ON_3dPoint(10, 40, 0), ON_3dPoint(50, 5, 0)};
    q.cursor = ON_3dPoint(10.3, 5.4, 0);
    r = dn::sketchInfer(doc, q);
    CHECK(!r.guide2.has_value());
    q.guideCrossings = true;
    r = dn::sketchInfer(doc, q);
    CHECK(r.guide.has_value() && r.guide2.has_value());
    CHECK(near(r.point.x, 10, 1e-9) && near(r.point.y, 5, 1e-9));
    if (testing::failed) std::printf("kind %s point %g,%g\n", dn::inferName(r.kind), r.point.x, r.point.y);
}

// Drawing a polyline by clicks: a point lands level with the middle of the face's side edges (a guide from it), another
// above the first point, the last closes on the first; the cut is exactly the rectangle the clicks meant.
TEST(dcut2_drawing_snaps_to_alignments)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    const int top = topFace(s.doc, b);
    CHECK(top >= 0);
    s.doc.clearSelection();
    s.said.clear();
    s.line("DrawCut Shape=Polyline");
    faceClick(s, b, top, ON_3dPoint(20, 20, 30));
    pointClick(s, ON_3dPoint(80, 20.6, 30));        // near the X axis from (20, 20): on it
    faceClick(s, b, top, ON_3dPoint(80.4, 31.1, 30));  // up from (80, 20), level with the side edges' middles: (80, 30)
    faceClick(s, b, top, ON_3dPoint(20.5, 30.7, 30));  // along X from there, above the first point: (20, 30)
    faceClick(s, b, top, ON_3dPoint(20.6, 19.5, 30));  // near the first point: closed
    s.type({"Depth=5"});
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 60 * 10 * 5));
    CHECK(solid(s.doc, b));
    const auto a = cutFaces(aliases(s.doc, b), 1);
    CHECK(a.size() == 5);
    if (testing::failed) {
        std::printf("volume %g faces:", volume(s.doc, b));
        printNames(a);
        std::printf("%s\n", s.said.c_str());
    }
}

// A typed length goes the way the cursor last showed; a start in the middle of a side makes no extra wall.
TEST(dcut2_typed_length_and_straight_points)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    const int top = topFace(s.doc, b);
    s.doc.clearSelection();
    s.line("DrawCut Shape=Polyline");
    faceClick(s, b, top, ON_3dPoint(40, 20, 30));  // the start, in the middle of the bottom side
    pointClick(s, ON_3dPoint(60, 20, 30));
    s.type({"20"});  // on along X: (80, 20)
    pointClick(s, ON_3dPoint(80, 40, 30));
    pointClick(s, ON_3dPoint(20, 40, 30));
    pointClick(s, ON_3dPoint(20, 20, 30));
    pointClick(s, ON_3dPoint(40, 20, 30));  // closed on the start
    s.type({"Depth=4"});
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 60 * 20 * 4));
    const auto a = cutFaces(aliases(s.doc, b), 1);
    CHECK(a.size() == 5);  // the floor and four walls
    CHECK(countPrefix(a, "cut1.wall.s") == 1);
    if (testing::failed) {
        printNames(a);
        std::printf("%s\n", s.said.c_str());
    }
}

// A notch over an edge: the outline runs past the top face (points off it lie on its plane); the part outside cuts air.
TEST(dcut2_notch_over_edge)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    const int top = topFace(s.doc, b);
    s.doc.clearSelection();
    s.line("DrawCut Shape=Polyline");
    faceClick(s, b, top, ON_3dPoint(40, 10, 30));
    pointClick(s, ON_3dPoint(60, 10, 30));
    pointClick(s, ON_3dPoint(60, -10, 30));  // off the face, past the front edge
    pointClick(s, ON_3dPoint(40, -10, 30));
    pointClick(s, ON_3dPoint(40, 10, 30));
    s.type({"Depth=10"});
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 20 * 10 * 10));
    CHECK(solid(s.doc, b));
    const auto a = cutFaces(aliases(s.doc, b), 1);
    CHECK(a.size() == 4);  // the floor, the back wall and the two side walls; none where the outline runs outside
    CHECK(countPrefix(a, "cut1.floor") == 1 && countPrefix(a, "cut1.wall.n") == 1 && countPrefix(a, "cut1.wall.s") == 0);
    CHECK(faces(s.doc, b) == 6 + 4);
    // The same in one line: Points= in the face's plane (0,0 its middle), running off it.
    Session t;
    const auto c = t.box(0, 0, 100, 60, 30);
    t.cut(c, "DrawCut Face=top Shape=Polyline Points=-10,-20;10,-20;10,-40;-10,-40 Depth=10");
    CHECK(near(100.0 * 60 * 30 - volume(t.doc, c), 2000));
    CHECK(cutFaces(aliases(t.doc, c), 1).size() == 4);
    if (testing::failed) {
        printNames(a);
        std::printf("%s\n%s\n", s.said.c_str(), t.said.c_str());
    }
}

// A step along a whole side: the rectangle runs past both ends; one floor and one wall, the box's faces trimmed.
TEST(dcut2_step_along_side)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    s.cut(b, "DrawCut Face=top Center=0,-30 Size=120,20 Depth=10");
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 100 * 10 * 10));
    CHECK(solid(s.doc, b));
    const auto a = cutFaces(aliases(s.doc, b), 1);
    CHECK(a.size() == 2);
    CHECK(countPrefix(a, "cut1.floor") == 1 && countPrefix(a, "cut1.wall.n") == 1);
    CHECK(faces(s.doc, b) == 8);
    // Through: the side taken off whole (a smaller box).
    Session t;
    const auto c = t.box(0, 0, 100, 60, 30);
    t.cut(c, "DrawCut Face=top Center=0,-30 Size=120,20 Depth=Through");
    CHECK(near(100.0 * 60 * 30 - volume(t.doc, c), 100 * 10 * 30));
    CHECK(faces(t.doc, c) == 6);
    if (testing::failed) {
        printNames(aliases(s.doc, b));
        std::printf("%s\n%s\n", s.said.c_str(), t.said.c_str());
    }
}

// The user's three cuts (2026-12-08): a square, a hexagon and a stepped polyline; each wall one face, the floor one face.
TEST(dcut2_three_cuts_clean_faces)
{
    Session s;
    const auto b = s.box(0, 0, 120, 80, 40);
    s.cut(b, "DrawCut Face=top Center=-30,15 Size=20,20 Depth=10");
    s.cut(b, "DrawCut Face=top Shape=Polygon Center=20,15 Radius=10 Sides=6 Depth=Through");
    // The polyline started in the middle of its long side, as the user drew it.
    s.cut(b, "DrawCut Face=top Shape=Polyline Points=-20,-25;40,-25;40,0;15,0;5,-10;-45,-10;-45,-25 Depth=Through");
    CHECK(solid(s.doc, b));
    const auto all = aliases(s.doc, b);
    CHECK(cutFaces(all, 1).size() == 5);
    CHECK(cutFaces(all, 2).size() == 6);
    CHECK(cutFaces(all, 3).size() == 6);
    CHECK(faces(s.doc, b) == 6 + 5 + 6 + 6);
    if (testing::failed) {
        printNames(all);
        std::printf("%s\n", s.said.c_str());
    }
}

// Through cutters only as deep as needed: just past the far side (a depth past it the same).
TEST(dcut2_through_cutter_depth)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=Through");
    const ON_BoundingBox cb = s.doc.find(cutterOf(s.doc, b))->geometry->BoundingBox();
    CHECK(cb.m_min.z < -1e-6 && cb.m_min.z > -2);  // under the bottom by less than 2 (the box is 30 high)
    s.cut(b, "DrawCut Face=top Center=30,0 Size=10,10 Depth=500");
    const ON_BoundingBox cb2 = s.doc.find(cutterOf(s.doc, b))->geometry->BoundingBox();
    CHECK(cb2.m_min.z < -1e-6 && cb2.m_min.z > -2);
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 20 * 10 * 30 + 10 * 10 * 30));
    // A depth equal to the box's height is through as well (no skin of no thickness left at the bottom).
    s.cut(b, "DrawCut Face=top Center=-30,0 Size=10,10 Depth=30");
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 20 * 10 * 30 + 2 * 10 * 10 * 30));
    CHECK(solid(s.doc, b));
    if (testing::failed) std::printf("cutter z %g %g\n%s\n", cb.m_min.z, cb2.m_min.z, s.said.c_str());
}

// ---- Card DCUT-3 (docs/commands/draw_cut.md, "DCUT-3"): switching mid-draw, handles, the face's grid and snaps, the
// coarse preview while dragging, chamfered rims, Square, the cutter's small lift.

namespace {

void dragInput(Session& s, int part, const ON_Line& ray, int arrow = -1)
{
    s.run.setCursorRay(ray, nullptr);
    dn::Input in;
    in.kind = dn::Input::Kind::Drag;
    in.part = part;
    if (arrow >= 0) in.text = "arrow " + std::to_string(arrow);
    in.point = ray.from;
    s.run.input(in);
}

// A drag of handle `arrow` from one mouse ray to another (pressed, moved, let go).
void drag(Session& s, int arrow, const ON_Line& from, const ON_Line& to)
{
    dragInput(s, 0, from, arrow);
    dragInput(s, 1, to);
    dragInput(s, 2, to);
}

ON_Line down(double x, double y) { return ON_Line(ON_3dPoint(x, y, 500), ON_3dPoint(x, y, -500)); }

// A box 100 x 60 x 30 and DrawCut started on its top at the face's middle (50, 30), a rectangle to (60, 35), depth 5.
dn::ObjectId startCut(Session& s)
{
    const auto b = s.box(0, 0, 100, 60, 30);
    const int top = topFace(s.doc, b);
    s.doc.clearSelection();
    s.run.setCursorRay(std::nullopt, [](const ON_3dPoint&) { return 0.05; });  // ten pixels: half a unit
    s.line("DrawCut");
    faceClick(s, b, top, ON_3dPoint(50.3, 29.8, 30));  // near the middle: taken, From=Center
    pointClick(s, ON_3dPoint(60, 35, 30));
    s.type({"Depth=5"});
    return b;
}

}  // namespace

// The face's middle, an edge's middle and the grid: the first click near the middle starts there and draws from the
// centre; near an edge's middle it starts there; a later point lands on the grid; the depth clicked steps by the grid.
TEST(dcut3_face_snaps_and_grid)
{
    Session s;
    const auto b = startCut(s);
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 20 * 10 * 5));  // centred at (50, 30): 20 x 10
    const auto c = cutterOf(s.doc, b);
    CHECK(c != 0);
    if (c) {
        const ON_BoundingBox bb = s.doc.find(c)->geometry->BoundingBox();
        CHECK(near(bb.Center().x, 50) && near(bb.Center().y, 30));
        // The cutter's lift above the face is small now (was a fifth of the outline's size).
        CHECK(bb.m_max.z > 30 && bb.m_max.z < 30.5);
        if (testing::failed) std::printf("cutter top %g\n", bb.m_max.z);
    }
    // Near the front edge's middle (50, 0); the corner clicked at (60.4, 10.3) lands on the grid (5 steps) at (60, 10); the
    // depth clicked at 4.6 below the face is one grid step, 5.
    Session t;
    const auto b2 = t.box(0, 0, 100, 60, 30);
    const int top = topFace(t.doc, b2);
    t.doc.clearSelection();
    t.line("DrawCut");
    faceClick(t, b2, top, ON_3dPoint(50.5, 0.6, 30));
    pointClick(t, ON_3dPoint(60.4, 10.3, 30));
    pointClick(t, ON_3dPoint(55, 5, 25.4));
    enterKey(t);
    CHECK(!t.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(t.doc, b2), 10 * 10 * 5));
    if (testing::failed) std::printf("removed %g / %g\n%s%s", 100.0 * 60 * 30 - volume(s.doc, b), 100.0 * 60 * 30 - volume(t.doc, b2), s.said.c_str(), t.said.c_str());
}

// Mode and shape switched while the cut waits: the preview changes at once, the result is the last choice.
TEST(dcut3_switch_mid_draw)
{
    Session s;
    const auto b = startCut(s);
    const ON_3dPoint cursor(70, 40, 30);
    const dn::Preview p0 = s.run.preview(cursor);
    CHECK(!p0.curves.empty() || !p0.shapes.empty() || !p0.marks.empty());
    s.type({"Mode=Join"});
    const dn::Preview p1 = s.run.preview(cursor);
    CHECK(p1.readout != p0.readout || p1.curves.size() != p0.curves.size());
    s.type({"Shape=Circle"});  // the rectangle's longer side as the diameter: radius 10
    const dn::Preview p2 = s.run.preview(cursor);
    CHECK(p2.readout != p1.readout || p2.curves.size() != p1.curves.size());
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(volume(s.doc, b) - 100.0 * 60 * 30, ON_PI * 100 * 5, 2e-3));
    // A rectangle drawn from its corner switched to a polyline keeps its place.
    Session t;
    const auto b2 = t.box(0, 0, 100, 60, 30);
    const int top = topFace(t.doc, b2);
    t.doc.clearSelection();
    t.line("DrawCut");
    faceClick(t, b2, top, ON_3dPoint(10, 10, 30));
    pointClick(t, ON_3dPoint(30, 20, 30));
    t.type({"Depth=5"});
    t.type({"Shape=Polyline"});
    enterKey(t);
    CHECK(!t.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(t.doc, b2), 1000));
    const auto c = cutterOf(t.doc, b2);
    if (c) CHECK(near(t.doc.find(c)->geometry->BoundingBox().Center().x, 20));
    if (testing::failed) std::printf("p0 %s | p1 %s | p2 %s\nvol %g / %g\n%s%s", p0.readout.c_str(), p1.readout.c_str(), p2.readout.c_str(), volume(s.doc, b), volume(t.doc, b2), s.said.c_str(), t.said.c_str());
}

// The handles: depth dragged (in grid steps), the cutter moved and turned by dragging, Rotate90, the fillet dragged.
TEST(dcut3_handles)
{
    Session s;
    const auto b = startCut(s);
    const dn::Preview p = s.run.preview(ON_3dPoint(70, 40, 30));
    CHECK(p.moreHandles.size() == 5);  // depth, wedge, fillet, move, turn
    // Depth: a ray across the depth arrow 8.4 below the face: 10 (grid steps of 5).
    drag(s, 0, ON_Line(ON_3dPoint(0, 30, 25), ON_3dPoint(100, 30, 25)), ON_Line(ON_3dPoint(0, 30, 21.6), ON_3dPoint(100, 30, 21.6)));
    // Move: from the middle to (70, 30).
    drag(s, 3, down(50, 30), down(70, 30));
    // Rotate90: the 20 x 10 rectangle stands 10 x 20.
    s.type({"Rotate90"});
    // Fillet: dragged 2 in from the corner toward the middle.
    const dn::Preview p2 = s.run.preview(ON_3dPoint(70, 40, 30));
    CHECK(p2.moreHandles.size() == 5);
    if (p2.moreHandles.size() == 5) {
        const auto& f = p2.moreHandles[2];
        ON_3dVector in = f.tip - f.base;
        in.Unitize();
        // The corner the handle hangs on: (70 +- 5, 30 +- 10), the nearest one on the handle's line.
        ON_3dPoint corner = ON_3dPoint::UnsetPoint;
        for (const ON_3dPoint& q : {ON_3dPoint(75, 40, 30), ON_3dPoint(65, 40, 30), ON_3dPoint(65, 20, 30), ON_3dPoint(75, 20, 30)})
            if (ON_CrossProduct(q - f.base, in).Length() < 1e-6 && (!corner.IsValid() || q.DistanceTo(f.base) < corner.DistanceTo(f.base))) corner = q;
        CHECK(corner.IsValid());
        if (corner.IsValid()) {
            const ON_3dPoint at = corner + in * 2;
            drag(s, 2, down(f.base.x, f.base.y), down(at.x, at.y));
        }
    }
    enterKey(s);
    CHECK(!s.run.active());
    const auto c = cutterOf(s.doc, b);
    if (c) {
        const ON_BoundingBox bb = s.doc.find(c)->geometry->BoundingBox();
        CHECK(near(bb.Center().x, 70) && near(bb.Center().y, 30));
        CHECK(near(bb.m_max.x - bb.m_min.x, 10, 1e-2) && near(bb.m_max.y - bb.m_min.y, 20, 1e-2));
        const auto spec = dn::cutSpecOf(*s.doc.find(c));
        CHECK(spec && near(spec->depth, 10) && near(spec->fillet, 2, 1e-2));
        if (testing::failed && spec) std::printf("depth %g fillet %g box %g..%g x %g..%g\n", spec->depth, spec->fillet, bb.m_min.x, bb.m_max.x, bb.m_min.y, bb.m_max.y);
    }
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), (200 - 4 * (4 - ON_PI)) * 10, 2e-3));
    if (testing::failed) std::printf("removed %g\n%s", 100.0 * 60 * 30 - volume(s.doc, b), s.said.c_str());
}

// Chamfered rims (Side as for Fillet) and Square=Yes.
TEST(dcut3_chamfer_and_square)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Chamfer=1 Side=Top");
    const double chamfered = 1e6 - volume(s.doc, b);
    CHECK(solid(s.doc, b));
    Session t;
    const auto b2 = t.box(0, 0, 100, 100, 100);
    t.cut(b2, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Fillet=1 Side=Top");
    const double filleted = 1e6 - volume(t.doc, b2);
    // The chamfer takes a triangle along the 60 rim (20 to 30), the fillet a quarter-round's corner (under 13, its own
    // corners rounded too).
    CHECK(chamfered > 1000 + 15 && chamfered < 1000 + 35);
    CHECK(filleted > 1000 + 2 && filleted < chamfered);
    // The chamfer can be changed on the cutter afterwards.
    const auto c = cutterOf(s.doc, b);
    s.select(c);
    s.type({"EditCutters Chamfer=2"});
    const double edited = 1e6 - volume(s.doc, b);
    CHECK(edited > chamfered + 20);
    // Square=Yes: the rectangle drawn to (60, 32) from the middle is 20 x 20.
    Session q;
    const auto b3 = q.box(0, 0, 100, 60, 30);
    q.doc.clearSelection();
    q.line("DrawCut Square=Yes");
    faceClick(q, b3, topFace(q.doc, b3), ON_3dPoint(50, 30, 30));
    pointClick(q, ON_3dPoint(60, 32, 30));
    q.type({"Depth=5"});
    enterKey(q);
    CHECK(near(100.0 * 60 * 30 - volume(q.doc, b3), 2000));
    if (testing::failed) std::printf("chamfer %g fillet %g edited %g square %g\n%s%s", chamfered, filleted, edited, 100.0 * 60 * 30 - volume(q.doc, b3), s.said.c_str(), q.said.c_str());
}

// The coarse preview while drawing on a solid of 1000+ faces: under 50 ms a frame (the exact cut when let go).
TEST(dcut3_coarse_preview_speed)
{
    Session h;
    const auto big = h.box(0, 0, 400, 400, 40);
    for (int i = 0; i < 20; ++i)
        h.cut(big, "DrawCut Face=top Corner=-190," + Session::num(-190 + i * 19) + " Size=8,8 Depth=4 Array=10,19,X Live=No");
    const int nf = faces(h.doc, big);
    CHECK(nf > 1000);
    h.doc.clearSelection();
    h.line("DrawCut");
    faceClick(h, big, topFace(h.doc, big), ON_3dPoint(203, 203, 40));
    const auto t0 = std::chrono::steady_clock::now();
    dn::Preview first = h.run.preview(ON_3dPoint(230, 230, 40));  // the coarse mesh made once
    const double firstMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(!first.marks.empty());
    double worst = 0, total = 0;
    for (int k = 0; k < 10; ++k) {
        const auto t1 = std::chrono::steady_clock::now();
        const dn::Preview p = h.run.preview(ON_3dPoint(225 + k, 228 - k, 40));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        CHECK(!p.marks.empty());
        worst = std::max(worst, ms), total += ms;
    }
    std::printf("  dcut3: coarse preview on a solid of %d faces: first %.1f ms, then %.1f ms average, %.1f ms worst\n", nf, firstMs, total / 10, worst);
    CHECK(total / 10 < 50);  // the average: a frame on a busy machine can be slower
    h.run.input(dn::Input::escape());
}

// The coarse preview of a large array whose copies overlap (a vent row drawn far too wide): still quick.
TEST(dcut3_coarse_preview_overlapping_array)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 20);
    s.doc.clearSelection();
    s.line("DrawCut From=Center Array=6,8,X Fillet=0.5 Side=Both Depth=3");
    faceClick(s, b, topFace(s.doc, b), ON_3dPoint(30, 30, 20));
    const auto t0 = std::chrono::steady_clock::now();
    const dn::Preview p = s.run.preview(ON_3dPoint(70, 50, 20));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("  dcut3: coarse preview of six overlapping 80 x 40 cutters: %.1f ms\n", ms);
    CHECK(ms < testing::loadScaled(0.5) * 1000);  // card 56A: strict only in the bench run
    (void)p;
    s.run.input(dn::Input::escape());
}

// A depth set in the panel beforehand (the next cut's settings): drawing the shape goes straight on to the pause.
TEST(dcut3_panel_default_depth)
{
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    CHECK(dn::setDrawCutDefault(s.doc, "Depth", "3").empty());
    CHECK(dn::setDrawCutDefault(s.doc, "From", "Center").empty());
    s.doc.clearSelection();
    s.line("DrawCut");
    faceClick(s, b, topFace(s.doc, b), ON_3dPoint(30, 30, 30));
    pointClick(s, ON_3dPoint(40, 40, 30));
    CHECK(s.run.active() && s.run.prompt().text.rfind("Press Enter", 0) == 0);
    enterKey(s);
    CHECK(!s.run.active());
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), 20 * 20 * 3));
    dn::resetDrawCutDefaults();
    if (testing::failed) std::printf("removed %g\n%s", 100.0 * 60 * 30 - volume(s.doc, b), s.said.c_str());
}


// ---- Card DCUT-4 (docs/commands/draw_cut.md, "DCUT-4"): more kinds of cut: corners rounded or chamfered on every shape,
// a grid array with its arrows, the radial array over an arc and round a picked centre, a free curve, a ring, and a
// groove all the way round (Mode=Loop).

namespace {

double ms(std::chrono::steady_clock::time_point t0) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }

std::string optionOf(const dn::Prompt& p, const char* name)
{
    for (const dn::OptionState& o : p.options)
        if (o.name == name) return o.value;
    return "<none>";
}

// The removed volume of one cut line on a fresh 100 box (top at z 100).
double removedOnBox(const std::string& line, std::string* said = nullptr, bool* closed = nullptr)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, line);
    if (said) *said = s.said;
    if (closed) *closed = solid(s.doc, b);
    return 1e6 - volume(s.doc, b);
}

// The pieces (closed shells) of a cutter object, each one's box.
std::vector<ON_BoundingBox> cutterPieces(const dn::Document& doc, dn::ObjectId c)
{
    std::vector<ON_BoundingBox> out;
    auto b = brepOf(doc.find(c)->geometry.get());
    if (!b) return out;
    ON_SimpleArray<ON_Brep*> parts;
    if (b->GetConnectedComponents(parts, false) == 0) return {b->BoundingBox()};
    for (int i = 0; i < parts.Count(); ++i) {
        out.push_back(parts[i]->BoundingBox());
        delete parts[i];
    }
    return out;
}

}  // namespace

// 1 方块倒角切 and 2 折线倒角切: Corner=Round|Chamfer[,size] on the rectangle, the polygon, a closed and an open polyline and
// a custom polyline; Fillet= (Corner Auto) now rounds an open polyline's corners too.
TEST(dcut4_corners_on_every_shape)
{
    std::string said;
    bool closed = false;
    // Rectangle 20 x 10, corners chamfered 2: four triangles of 2 x 2 / 2 less.
    double r = removedOnBox("DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Corner=Chamfer,2", &said, &closed);
    CHECK(near(r, (200 - 4 * 2) * 5));
    CHECK(closed);
    if (testing::failed) std::printf("rect chamfer %g\n%s", r, said.c_str());
    // Auto size: 15% of the shorter side (1.5): the same with CornerSize=Auto.
    r = removedOnBox("DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Corner=Chamfer CornerSize=Auto");
    CHECK(near(r, (200 - 4 * 1.5 * 1.5 / 2) * 5));
    // Rounded 3: each corner (1 - pi/4) 9 less.
    r = removedOnBox("DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Corner=Round,3");
    CHECK(near(r, (200 - 4 * (1 - ON_PI / 4) * 9) * 5));
    // A hexagon of radius 10 rounded 2: at 120 degrees each corner loses r^2 (1/tan 60 - pi/6).
    r = removedOnBox("DrawCut Face=top Shape=Polygon Sides=6 Center=0,0 Radius=10 Depth=5 Corner=Round,2");
    CHECK(near(r, (1.5 * std::sqrt(3.0) * 100 - 6 * 4 * (1 / std::tan(ON_PI / 3) - ON_PI / 6)) * 5));
    // A closed polyline square 20, chamfered 3.
    r = removedOnBox("DrawCut Face=top Shape=Polyline Points=-10,-10;10,-10;10,10;-10,10 Depth=5 Corner=Chamfer,3");
    CHECK(near(r, (400 - 4 * 4.5) * 5));
    // Corner=Sharp beats Fillet= on the outline.
    r = removedOnBox("DrawCut Face=top Center=0,0 Size=20,10 Depth=5 Fillet=2 Corner=Sharp");
    CHECK(near(r, 1000));
    // An open polyline made a slot 2 wide: its corner rounded (Corner=Round and, as before card DCUT-4 forgot, Fillet=).
    const double sharp = removedOnBox("DrawCut Face=top Shape=Polyline Points=-20,0;0,0;0,20 Closed=No Thickness=2 Depth=3");
    const double round = removedOnBox("DrawCut Face=top Shape=Polyline Points=-20,0;0,0;0,20 Closed=No Thickness=2 Depth=3 Corner=Round,5", &said, &closed);
    const double byFillet = removedOnBox("DrawCut Face=top Shape=Polyline Points=-20,0;0,0;0,20 Closed=No Thickness=2 Depth=3 Fillet=5");
    const double chamf = removedOnBox("DrawCut Face=top Shape=Polyline Points=-20,0;0,0;0,20 Closed=No Thickness=2 Depth=3 Corner=Chamfer,5");
    CHECK(closed);
    // The rounded centre line is shorter by 2r - r pi/2 (r 5): the slot's volume follows its centre line's length.
    CHECK(near(sharp - round, (10 - 5 * ON_PI / 2) * 2 * 3, 2e-2));
    CHECK(near(round, byFillet));
    CHECK(chamf < sharp && chamf < round);
    if (testing::failed) std::printf("open slot: sharp %g round %g fillet %g chamfer %g\n%s", sharp, round, byFillet, chamf, said.c_str());
    // A custom curve with corners (a rectangle drawn as a curve on the top): chamfered like the rectangle.
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.type({"Rectangle", "40,45,100", "60,55,100"});
    const dn::ObjectId curve = s.last();
    CHECK(ON_Curve::Cast(s.doc.find(curve)->geometry.get()) != nullptr);
    s.cut(b, "DrawCut Face=top Shape=Custom Curve=#" + std::to_string(curve) + " Center=0,0 Depth=5 Corner=Chamfer,2");
    CHECK(near(1e6 - volume(s.doc, b), (200 - 8) * 5));
    if (testing::failed) std::printf("custom %g\n%s", 1e6 - volume(s.doc, b), s.said.c_str());
}

// 3 阵列切: a grid (Array=nx,ny,sx,sy and count,spacing,axis,rows,rowSpacing), Auto spacing, and the arrows that drag the
// spacing and the count.
TEST(dcut4_array_grid_and_arrows)
{
    std::string said;
    double r = removedOnBox("DrawCut Face=top Center=-30,-30 Size=4,4 Depth=2 Array=4,3,10,12", &said);
    CHECK(near(r, 12 * 16 * 2));
    CHECK(said.find("12 cuts") != std::string::npos);
    r = removedOnBox("DrawCut Face=top Center=-30,-30 Size=4,4 Depth=2 Array=3,10,Y,2,15");
    CHECK(near(r, 6 * 16 * 2));
    // Auto: one and a half times the shape (6 apart): 3 x 2 holes that do not touch.
    r = removedOnBox("DrawCut Face=top Center=0,0 Size=4,4 Depth=2 Array=3,Auto,X,2,Auto", &said);
    CHECK(near(r, 6 * 16 * 2));
    if (testing::failed) std::printf("grid %g\n%s", r, said.c_str());
    // The arrows: a row of 2, 25 apart, on the 100 x 60 x 30 box; drag the second copy to 30 apart, the count arrow out to 3.
    Session s;
    startCut(s);  // a 20 x 10 rectangle at (50, 30), depth 5
    s.type({"Array=2,25,X"});
    const dn::Preview p = s.run.preview(ON_3dPoint(70, 40, 30));
    CHECK(p.moreHandles.size() == 7);  // depth, wedge, fillet, move, turn, spacing, count
    if (p.moreHandles.size() == 7) {
        CHECK(std::abs(p.moreHandles[5].base.x - 75) < 3 && std::abs(p.moreHandles[5].base.y - 30) < 1e-6);
        drag(s, 5, down(75, 30), down(80.2, 30));  // on the face's grid: 30
        CHECK(optionOf(s.run.prompt(), "Array") == "2,30,X");
        drag(s, 6, down(95, 30), down(50 + 60.2, 30));  // 60 out: 3 copies
        CHECK(optionOf(s.run.prompt(), "Array") == "3,30,X");
        if (testing::failed) std::printf("array %s\n", optionOf(s.run.prompt(), "Array").c_str());
    }
    s.type({"Array=2,25,X,2,15"});
    CHECK(s.run.preview(ON_3dPoint(70, 40, 30)).moreHandles.size() == 9);  // and the rows' two
    s.run.input(dn::Input::escape());
    s.run.input(dn::Input::escape());
    s.run.input(dn::Input::escape());
}

// 4 轴心阵列切: radial copies all round, over an arc (both ends), kept straight, about an axis of its own (round a
// cylinder's side), and round a centre picked in the view (a face's corner snaps).
TEST(dcut4_radial_arc_axis_pick)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "40", "20"});
    const auto cyl = s.last();
    const double v0 = volume(s.doc, cyl);
    s.cut(cyl, "DrawCut Shape=Circle Center=25,0,20 Radius=4 Depth=5 Radial=6");
    CHECK(near(v0 - volume(s.doc, cyl), 6 * ON_PI * 16 * 5, 2e-3));
    // An arc of 90 degrees, four copies: at 0, 30, 60 and 90 degrees round the axis.
    Session a;
    a.type({"Cylinder", "0,0,0", "40", "20"});
    const auto c2 = a.last();
    a.cut(c2, "DrawCut Shape=Circle Center=25,0,20 Radius=4 Depth=5 Radial=4,90");
    const auto pcs = cutterPieces(a.doc, cutterOf(a.doc, c2));
    CHECK(pcs.size() == 4);
    bool at90 = false, at30 = false;
    for (const auto& bb : pcs) {
        at90 = at90 || (near(bb.Center().x, 0, 1e-2) && near(bb.Center().y, 25, 1e-3));
        at30 = at30 || (near(bb.Center().x, 25 * std::cos(ON_PI / 6), 1e-3) && near(bb.Center().y, 12.5, 1e-3));
    }
    CHECK(at90 && at30);
    // Kept straight (No): a 10 x 2 bar moved round stays along x.
    Session k;
    k.type({"Cylinder", "0,0,0", "40", "20"});
    const auto c3 = k.last();
    k.cut(c3, "DrawCut Center=25,0,20 Size=10,2 Depth=3 Radial=4,360,No");
    for (const auto& bb : cutterPieces(k.doc, cutterOf(k.doc, c3))) CHECK(near(bb.m_max.x - bb.m_min.x, 10, 1e-3) && near(bb.m_max.y - bb.m_min.y, 2, 1e-3));
    // Turned (Yes, the default): the copy at 90 degrees stands along y.
    Session t;
    t.type({"Cylinder", "0,0,0", "40", "20"});
    const auto c4 = t.last();
    t.cut(c4, "DrawCut Center=25,0,20 Size=10,2 Depth=3 Radial=4");
    int along = 0;
    for (const auto& bb : cutterPieces(t.doc, cutterOf(t.doc, c4))) along += near(bb.m_max.y - bb.m_min.y, 10, 1e-3);
    CHECK(along == 2);
    // About the cylinder's own axis from a point on its side: six holes round the side.
    Session sd;
    sd.type({"Cylinder", "0,0,0", "20", "40"});
    const auto c5 = sd.last();
    const double w0 = volume(sd.doc, c5);
    sd.cut(c5, "DrawCut Shape=Circle Center=20,0,20 Radius=2 Depth=4");
    const double one = w0 - volume(sd.doc, c5);
    Session sd6;
    sd6.type({"Cylinder", "0,0,0", "20", "40"});
    const auto c6 = sd6.last();
    sd6.cut(c6, "DrawCut Shape=Circle Center=20,0,20 Radius=2 Depth=4 Radial=6 RadialAxis=Z");
    CHECK(one > 0 && near(w0 - volume(sd6.doc, c6), 6 * one, 1e-3));
    if (testing::failed) std::printf("side: one %g six %g\n%s", one, w0 - volume(sd6.doc, c6), sd6.said.c_str());
    // On a box away from the origin: round the face's middle (50, 30), not the origin (the panel's defaults, made while the
    // program started, once read the unset centre as 0,0,0).
    Session o;
    const auto ob = o.box(0, 0, 100, 60, 30);
    o.cut(ob, "DrawCut Shape=Circle Face=top Center=18,0 Radius=4 Depth=6 Radial=8");
    const auto opcs = cutterPieces(o.doc, cutterOf(o.doc, ob));
    CHECK(opcs.size() == 8);
    for (const auto& bb : opcs) CHECK(near(ON_2dPoint(bb.Center().x - 50, bb.Center().y - 30).DistanceTo(ON_2dPoint::Origin), 18, 1e-3));
    CHECK(near(100.0 * 60 * 30 - volume(o.doc, ob), 8 * ON_PI * 16 * 6, 2e-3));
    // Picked in the view: PickCenter at the pause, a click near the top's corner (0, 0) snaps to it.
    Session p;
    const auto b = startCut(p);
    p.type({"Radial=4"});
    p.type({"PickCenter"});
    CHECK(p.run.active() && p.run.prompt().text.find("centre") != std::string::npos);
    faceClick(p, b, topFace(p.doc, b), ON_3dPoint(0.3, 0.2, 30));
    CHECK(p.run.prompt().text.rfind("Press Enter", 0) == 0);
    enterKey(p);
    CHECK(!p.run.active());
    const auto spec = dn::cutSpecOf(*p.doc.find(cutterOf(p.doc, b)));
    CHECK(spec && spec->radialCenter.IsValid() && spec->radialCenter.DistanceTo(ON_3dPoint(0, 0, 30)) < 1e-6);
    CHECK(spec && spec->radialCount == 4);
    if (testing::failed) std::printf("%s%s%s", s.said.c_str(), a.said.c_str(), p.said.c_str());
}

// 5 NURBS 曲线切: Shape=Curve through points or by control points, closed or open with a thickness (a curved slot); drawn
// by clicks, closed by clicking the first point again.
TEST(dcut4_curve_shape)
{
    std::string said;
    bool closed = false;
    const char* pts = "Points=-20,-10;0,-15;20,-10;15,10;-15,10";
    const double polyArea = 0.5 * std::abs((-20 * -15 - 0 * -10) + (0 * -10 - 20 * -15) + (20 * 10 - 15 * -10) + (15 * 10 - -15 * 10) + (-15 * -10 - -20 * 10));
    const double through = removedOnBox(std::string("DrawCut Face=top Shape=Curve ") + pts + " Closed=Yes Depth=3", &said, &closed);
    CHECK(closed);
    CHECK(through > 0.9 * polyArea * 3 && through < 1.4 * polyArea * 3);  // a smooth curve through the corners bulges out
    const double control = removedOnBox(std::string("DrawCut Face=top Shape=Curve CurveKind=Control ") + pts + " Closed=Yes Depth=3");
    CHECK(control > 0.4 * polyArea * 3 && control < through);  // pulled by the points: inside them
    const double slot = removedOnBox("DrawCut Face=top Shape=Curve Points=-20,0;-7,8;7,-8;20,0 Closed=No Thickness=2 Depth=2", &said, &closed);
    CHECK(closed && slot > 2 * 2 * 40 && slot < 2 * 2 * 60);
    if (testing::failed) std::printf("through %g control %g (polygon %g) slot %g\n%s", through, control, polyArea * 3, slot, said.c_str());
    // Points= after Shape=Curve keep it a curve; the recipe says so.
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, std::string("DrawCut Face=top Shape=Curve ") + pts + " Closed=Yes Depth=3");
    const auto spec = dn::cutSpecOf(*s.doc.find(cutterOf(s.doc, b)));
    CHECK(spec && spec->shape == dn::CutShape::Curve && spec->curveThrough);
    // By clicks on the 100 x 60 x 30 box: four points, the first again closes it.
    Session c;
    const auto b2 = c.box(0, 0, 100, 60, 30);
    c.doc.clearSelection();
    c.line("DrawCut Shape=Curve Depth=4");
    faceClick(c, b2, topFace(c.doc, b2), ON_3dPoint(30, 20, 30));
    pointClick(c, ON_3dPoint(70, 22, 30));
    pointClick(c, ON_3dPoint(68, 45, 30));
    pointClick(c, ON_3dPoint(35, 42, 30));
    pointClick(c, ON_3dPoint(30, 20, 30));
    CHECK(c.run.active() && c.run.prompt().text.rfind("Press Enter", 0) == 0);
    enterKey(c);
    CHECK(!c.run.active());
    CHECK(solid(c.doc, b2) && 100.0 * 60 * 30 - volume(c.doc, b2) > 4 * 800);
    if (testing::failed) std::printf("clicked curve %g\n%s", 100.0 * 60 * 30 - volume(c.doc, b2), c.said.c_str());
}

// 6a 环切 Shape=Ring: a ring groove (RingWidth= or Inner=), a ring standing up (Join), scored (Knife).
TEST(dcut4_ring)
{
    std::string said;
    bool closed = false;
    double r = removedOnBox("DrawCut Face=top Shape=Ring Center=0,0 Radius=10 RingWidth=2 Depth=3", &said, &closed);
    CHECK(closed && near(r, ON_PI * (100 - 64) * 3, 2e-3));
    if (testing::failed) std::printf("ring %g\n%s", r, said.c_str());
    r = removedOnBox("DrawCut Face=top Shape=Ring Center=0,0 Radius=10 Inner=6 Depth=3");
    CHECK(near(r, ON_PI * (100 - 36) * 3, 2e-3));
    r = removedOnBox("DrawCut Mode=Join Face=top Shape=Ring Center=0,0 Radius=10 RingWidth=2 Depth=3", &said, &closed);
    CHECK(closed && near(-r, ON_PI * 36 * 3, 2e-3));
    Session k;
    const auto b = k.box(0, 0, 100, 100, 100);
    const int f0 = faces(k.doc, b);
    k.cut(b, "DrawCut Mode=Knife Face=top Shape=Ring Center=0,0 Radius=10 RingWidth=2");
    CHECK(faces(k.doc, b) >= f0 + 2);
    CHECK(near(volume(k.doc, b), 1e6));
}

// 6b 环切 Mode=Loop: a groove all the way round where a plane cuts the object: across a face through the point (a seam
// round a box), along the face at an offset (a ring round a cylinder), square, V and round profiles; live.
TEST(dcut4_loop)
{
    std::string said;
    // Round the 100 x 60 x 30 box, 5 above the front face's middle (z 20): 2 wide, 1 deep: (100 x 60 - 98 x 58) x 2.
    Session s;
    const auto b = s.box(0, 0, 100, 60, 30);
    auto t0 = std::chrono::steady_clock::now();
    s.cut(b, "DrawCut Mode=Loop Center=50,0,20 LoopWidth=2 Depth=1");
    const double loopMs = ms(t0);
    const double square = 100.0 * 60 * 30 - volume(s.doc, b);
    CHECK(solid(s.doc, b));
    CHECK(near(square, (6000 - 98 * 58) * 2.0));
    const auto c = cutterOf(s.doc, b);
    if (c) {
        const ON_BoundingBox bb = s.doc.find(c)->geometry->BoundingBox();
        CHECK(near(bb.Center().z, 20) && bb.m_max.z - bb.m_min.z > 1.99 && bb.m_max.z - bb.m_min.z < 3);  // (the inner walls' surfaces run a little past)
    }
    if (testing::failed) std::printf("square loop %g\n%s", square, s.said.c_str());
    // Live: EditCutters LoopWidth=4 doubles it; the cutter moved up 3, the groove follows.
    s.select(c);
    s.type({"EditCutters LoopWidth=4"});
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), (6000 - 98 * 58) * 4.0));
    s.select(c);
    s.type({"Move", "0,0,0", "0,0,3"});
    const ON_BoundingBox moved = s.doc.find(cutterOf(s.doc, b))->geometry->BoundingBox();
    CHECK(near(moved.Center().z, 23));
    CHECK(near(100.0 * 60 * 30 - volume(s.doc, b), (6000 - 98 * 58) * 4.0));
    // V: a triangle 2 wide and 1 deep all round: integral of 2 (1 - x) (320 - 8x) over x 0..1.
    Session v;
    const auto bv = v.box(0, 0, 100, 60, 30);
    t0 = std::chrono::steady_clock::now();
    v.cut(bv, "DrawCut Mode=Loop Center=50,0,20 LoopWidth=2 Depth=1 Profile=V");
    const double vMs = ms(t0);
    const double vee = 100.0 * 60 * 30 - volume(v.doc, bv);
    CHECK(solid(v.doc, bv));
    CHECK(near(vee, 2 * (320 - 164 + 8.0 / 3), 1e-2));
    // Round: between the two.
    Session u;
    const auto bu = u.box(0, 0, 100, 60, 30);
    u.cut(bu, "DrawCut Mode=Loop Center=50,0,20 LoopWidth=2 Depth=1 Profile=Round");
    const double rnd = 100.0 * 60 * 30 - volume(u.doc, bu);
    CHECK(solid(u.doc, bu));
    CHECK(rnd > vee && rnd < square - 1);
    if (testing::failed) std::printf("V %g round %g square %g\n%s%s", vee, rnd, square, v.said.c_str(), u.said.c_str());
    // Along the face: round a cylinder 10 below its top: pi (20^2 - 19^2) x 2.
    Session cy;
    cy.type({"Cylinder", "0,0,0", "20", "40"});
    const auto cid = cy.last();
    const double cv0 = volume(cy.doc, cid);
    t0 = std::chrono::steady_clock::now();
    cy.cut(cid, "DrawCut Mode=Loop Center=0,0,40 LoopPlane=Face LoopOffset=10 LoopWidth=2 Depth=1");
    const double cylMs = ms(t0);
    CHECK(solid(cy.doc, cid));
    CHECK(near(cv0 - volume(cy.doc, cid), ON_PI * (400 - 361) * 2, 2e-3));
    if (const auto cc = cutterOf(cy.doc, cid)) CHECK(near(cy.doc.find(cc)->geometry->BoundingBox().Center().z, 30));
    // Across a cylinder's side, turned (Rotate90): a ring round it at the height clicked.
    Session cs;
    cs.type({"Cylinder", "0,0,0", "20", "40"});
    const auto cid2 = cs.last();
    cs.cut(cid2, "DrawCut Mode=Loop Center=20,0,25 LoopWidth=2 Depth=1");
    CHECK(near(cv0 - volume(cs.doc, cid2), ON_PI * (400 - 361) * 2, 2e-3));
    std::printf("  dcut4: loop cuts: box square %.0f ms, box V %.0f ms, cylinder %.0f ms\n", loopMs, vMs, cylMs);
    if (testing::failed) std::printf("%s%s", cy.said.c_str(), cs.said.c_str());
    // Clicked: a loop needs no shape: the face click goes straight to the pause; Rotate90 turns it to run vertically.
    Session k;
    const auto bk = k.box(0, 0, 100, 60, 30);
    k.doc.clearSelection();
    k.line("DrawCut Mode=Loop LoopWidth=2 Depth=1");
    int front = -1;
    if (auto br = brepOf(k.doc.find(bk)->geometry.get()))
        for (int f = 0; f < br->m_F.Count(); ++f)
            if (std::abs(dn::faceMiddlePoint(*br, f).y) < 1e-6) front = f;
    CHECK(front >= 0);
    faceClick(k, bk, front, ON_3dPoint(30, 0, 12));
    CHECK(k.run.active() && k.run.prompt().text.rfind("Press Enter", 0) == 0);
    CHECK(!k.run.preview(ON_3dPoint(30, 0, 12)).marks.empty());  // the groove drawn red
    k.type({"Rotate90"});
    enterKey(k);
    CHECK(!k.run.active());
    // Vertical, square to the front at x 30: round the 60 x 30 section.
    CHECK(near(100.0 * 60 * 30 - volume(k.doc, bk), (1800 - 58 * 28) * 2.0));
    if (testing::failed) std::printf("clicked loop %g\n%s", 100.0 * 60 * 30 - volume(k.doc, bk), k.said.c_str());
}

// The new settings are kept in the cutter's recipe (the 3dm user text) and read back the same.
TEST(dcut4_recipe_text)
{
    dn::CutSpec s;
    s.mode = dn::CutMode::Loop;
    s.shape = dn::CutShape::Ring;
    s.corner = dn::CutCorner::Chamfer, s.cornerSize = 1.5;
    s.arrayCount = 3, s.arraySpacing = 0, s.arrayRows = 2, s.arrayRowSpacing = 7;
    s.radialCount = 5, s.radialAngle = 120, s.radialTurn = false, s.radialAxis = ON_3dVector::ZAxis;
    s.ringWidth = 2.5, s.ringInner = 0;
    s.loopWidth = 3, s.profile = dn::LoopProfile::V, s.loopAcross = false, s.loopOffset = 4;
    dn::CutSpec r;
    std::string why;
    CHECK(dn::cutSpecFromText(dn::cutSpecText(s), r, why));
    CHECK(r.mode == s.mode && r.shape == s.shape && r.corner == s.corner && r.cornerSize == s.cornerSize);
    CHECK(r.arrayRows == 2 && r.arrayRowSpacing == 7 && r.radialAngle == 120 && !r.radialTurn && r.radialAxis == ON_3dVector::ZAxis);
    CHECK(r.ringWidth == 2.5 && r.loopWidth == 3 && r.profile == dn::LoopProfile::V && !r.loopAcross && r.loopOffset == 4);
    dn::CutSpec c;
    c.shape = dn::CutShape::Curve, c.curveThrough = false;
    CHECK(dn::cutSpecFromText(dn::cutSpecText(c), r, why) && r.shape == dn::CutShape::Curve && !r.curveThrough);
    // Older recipes (no new keys) read as before: Auto corners, no rows, radial all round.
    dn::CutSpec old;
    CHECK(dn::cutSpecFromText("Mode=Cut;Shape=Rect;Fillet=2;Array=3,10,X;Radial=4", old, why));
    CHECK(old.corner == dn::CutCorner::Auto && old.arrayRows == 1 && old.radialAngle == 360 && old.radialTurn);
}

// The one-line examples given to AI clients (describe_command DrawCut, "Card DCUT-4" in its notes) run on the guide's box
// (and cylinder) and change it.
TEST(dcut4_guide_examples_run)
{
    const char* onBox[] = {
        "DrawCut Face=top Center=0,0 Size=20,10 Depth=3 Corner=Chamfer,2",
        "DrawCut Face=top Shape=Polyline Points=-15,-6;5,-6;5,6 Closed=No Thickness=2 Depth=2 Corner=Round,3",
        "DrawCut Face=top Center=-12,-5 Size=4,3 Depth=2 Array=4,2,8,10",
        "DrawCut Face=top Center=-12,0 Size=3,3 Depth=2 Array=5,Auto,X,3,Auto",
        "DrawCut Face=top Shape=Curve Points=-15,0;-5,6;5,-6;15,0 Closed=No Thickness=1.5 Depth=2",
        "DrawCut Face=top Shape=Curve CurveKind=Control Points=-10,-5;0,-8;10,-5;8,6;-8,6 Closed=Yes Depth=2",
        "DrawCut Face=top Shape=Ring Center=0,0 Radius=8 RingWidth=1.5 Depth=2",
        "DrawCut Mode=Join Face=top Shape=Ring Center=0,0 Radius=8 RingWidth=1 Depth=1",
        "DrawCut Mode=Loop Face=side.south Center=0,2 LoopWidth=1 Depth=0.5",
        "DrawCut Mode=Loop Face=top LoopPlane=Face LoopOffset=3 LoopWidth=1 Depth=0.5 Profile=V",
    };
    for (const char* line : onBox) {
        Session s;
        s.type({"Box 0,0,0 40,20,0 10"});
        const auto b = s.last();
        const double v0 = volume(s.doc, b);
        const auto t0 = std::chrono::steady_clock::now();
        s.cut(b, line);
        const double took = ms(t0);
        const double v1 = volume(s.doc, b);
        CHECK(!s.run.active() && solid(s.doc, b) && std::abs(v1 - v0) > 1e-3);
        std::printf("  dcut4: %.0f ms  %s  (volume %+.4g)\n", took, line, v1 - v0);
        if (testing::failed) std::printf("%s", s.said.c_str());
    }
    const char* onCylinder[] = {
        "DrawCut Shape=Circle Face=top Center=12,0 Radius=2 Depth=3 Radial=8",
        "DrawCut Shape=Circle Face=top Center=12,0 Radius=2 Depth=3 Radial=5,180",
        "DrawCut Mode=Loop Face=top LoopPlane=Face LoopOffset=4 LoopWidth=1.5 Depth=0.8 Profile=Round",
    };
    for (const char* line : onCylinder) {
        Session s;
        s.type({"Cylinder 0,0,0 20 10"});
        const auto c = s.last();
        const double v0 = volume(s.doc, c);
        const auto t0 = std::chrono::steady_clock::now();
        s.cut(c, line);
        const double took = ms(t0);
        const double v1 = volume(s.doc, c);
        CHECK(!s.run.active() && solid(s.doc, c) && std::abs(v1 - v0) > 1e-3);
        std::printf("  dcut4: %.0f ms  %s  (on a cylinder, volume %+.4g)\n", took, line, v1 - v0);
        if (testing::failed) std::printf("%s", s.said.c_str());
    }
}

// Weight and speed: a loop round a solid of 1000+ faces, and 24 radial holes, timed.
TEST(dcut4_speed)
{
    Session h;
    const auto big = h.box(0, 0, 400, 400, 40);
    for (int i = 0; i < 20; ++i)
        h.cut(big, "DrawCut Face=top Corner=-190," + Session::num(-190 + i * 19) + " Size=8,8 Depth=4 Array=10,19,X Live=No");
    const int nf = faces(h.doc, big);
    CHECK(nf > 1000);
    auto t0 = std::chrono::steady_clock::now();
    h.cut(big, "DrawCut Mode=Loop Center=200,0,20 LoopWidth=2 Depth=1");
    const double loopMs = ms(t0);
    CHECK(solid(h.doc, big));
    CHECK(faces(h.doc, big) > nf);
    Session r;
    r.type({"Cylinder", "0,0,0", "40", "20"});
    const auto c = r.last();
    t0 = std::chrono::steady_clock::now();
    r.cut(c, "DrawCut Shape=Circle Center=30,0,20 Radius=2 Depth=5 Radial=24");
    const double radialMs = ms(t0);
    CHECK(solid(r.doc, c));
    std::printf("  dcut4: a loop round a solid of %d faces %.0f ms (then %d faces); 24 radial holes in a cylinder %.0f ms (%d faces)\n", nf, loopMs,
                faces(h.doc, big), radialMs, faces(r.doc, c));
    // Copies on a side: round a cylinder's own axis, and an arc on a box's side.
    Session sc;
    sc.type({"Cylinder", "0,0,0", "30", "30"});
    const auto sc1 = sc.last();
    t0 = std::chrono::steady_clock::now();
    sc.cut(sc1, "DrawCut Shape=Circle Center=30,0,12 Radius=3 Depth=4 Radial=10 RadialAxis=Z");
    const double sideMs = ms(t0);
    CHECK(solid(sc.doc, sc1));
    Session sb;
    const auto sb1 = sb.box(0, 0, 100, 60, 30);
    t0 = std::chrono::steady_clock::now();
    sb.cut(sb1, "DrawCut Face=side.south Center=-10,0 Size=5,2 Depth=3 Radial=5,180,No");
    const double arcMs = ms(t0);
    CHECK(solid(sb.doc, sb1) && near(100.0 * 60 * 30 - volume(sb.doc, sb1), 5 * 10 * 3, 1e-3));
    std::printf("  dcut4: 10 holes round a cylinder's side %.0f ms (%d faces); 5 on an arc on a box's side %.0f ms\n", sideMs, faces(sc.doc, sc1), arcMs);
    if (testing::failed) std::printf("%s%s", sc.said.c_str(), sb.said.c_str());
    // A second cut on a solid already holding eight live holes: the surface's heights over the outline are found with one
    // mesh of the solid (it was meshed for each of 50 rays: 2.4 s, now about a tenth of a second).
    Session two;
    const auto tb = two.box(0, 0, 100, 60, 30);
    two.cut(tb, "DrawCut Shape=Circle Face=top Center=18,0 Radius=4 Depth=6 Radial=8");
    t0 = std::chrono::steady_clock::now();
    two.cut(tb, "DrawCut Face=top Center=-30,0 Size=5,2 Depth=3");
    const double secondMs = ms(t0);
    CHECK(solid(two.doc, tb) && secondMs < testing::loadScaled(1.5) * 1000);  // card 56A: strict only in the bench run
    std::printf("  dcut4: a second cut on a solid with 8 live holes %.0f ms\n", secondMs);
}

// ---- card DCUT-LIST: the cutters as a list ------------------------------------------------------------------------------

namespace {
std::vector<dn::ObjectId> rowCutters(const std::vector<dn::CutterRow>& rows)
{
    std::vector<dn::ObjectId> out;
    for (const auto& r : rows) out.push_back(r.cutter);
    return out;
}
const dn::CutterRow* rowOf(const std::vector<dn::CutterRow>& rows, dn::ObjectId c)
{
    for (const auto& r : rows)
        if (r.cutter == c) return &r;
    return nullptr;
}
}  // namespace

// What the list holds: every cutter with nothing given, grouped by target in layer order, loose ones last; a target's; a
// cutter given stands for its target's cutters.
TEST(dcutlist_rows)
{
    Session s;
    const auto a = s.box(0, 0, 100, 100, 50);
    s.cut(a, "DrawCut Face=top Center=-20,0 Size=10,10 Depth=5");
    s.cut(a, "DrawCut Shape=Circle Face=top Center=20,0 Radius=4 Depth=5");
    const auto b = s.box(200, 0, 300, 100, 50);
    s.cut(b, "DrawCut Shape=Polygon Face=top Center=0,0 Radius=6 Depth=5");
    const auto ca = dn::cuttersOf(s.doc, a), cb = dn::cuttersOf(s.doc, b);
    CHECK(ca.size() == 2 && cb.size() == 1);
    s.doc.clearSelection();
    s.type({"DrawCut Mode=Make Size=10,10 Depth=5 Center=0,300"});
    const auto loose = s.last();
    const auto all = dn::cutterRows(s.doc, {});
    CHECK(all.size() == 4);
    if (all.size() == 4 && ca.size() == 2 && cb.size() == 1) {
        CHECK(rowCutters(all) == (std::vector<dn::ObjectId>{ca[0], ca[1], cb[0], loose}));
        CHECK(all[0].target == a && all[2].target == b && all[3].target == 0);
        CHECK(all[0].shape == "Rect" && all[0].mode == "Cut" && all[1].shape == "Circle" && all[2].shape == "Polygon");
        CHECK(all[0].shown && all[0].cutOn);
        CHECK(!all[0].name.empty() && !all[0].targetName.empty());
    }
    CHECK(rowCutters(dn::cutterRows(s.doc, {b})) == cb);
    CHECK(rowCutters(dn::cutterRows(s.doc, {ca.back()})) == ca);  // a cutter: its neighbours too
    CHECK(rowCutters(dn::cutterRows(s.doc, {loose})) == std::vector<dn::ObjectId>{loose});
    s.doc.setSelection({ca[0]});
    CHECK(dn::cutterRows(s.doc, {a})[0].selected && !dn::cutterRows(s.doc, {a})[1].selected);
    // MCP's op=cutters says the same.
    const std::string j = dn::cutterRowsInfo(s.doc, {a}).json();
    CHECK(j.find("\"shape\": \"Circle\"") != std::string::npos || j.find("\"shape\":\"Circle\"") != std::string::npos);
    if (testing::failed) std::printf("%s\n%s\n", j.c_str(), s.said.c_str());
}

// The switch: Cut=Off gives the object back uncut (the cutter kept, the selection as it was), Cut=On cuts again; each one
// undo step. The eye: Frame=Hide hides only the cutter (the cut stays).
TEST(dcutlist_cut_switch_and_frame)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5");
    s.cut(b, "DrawCut Shape=Circle Face=top Center=30,30 Radius=5 Depth=4");
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(cs.size() == 2);
    if (cs.size() != 2) return;
    const double both = 1e6 - volume(s.doc, b);
    s.doc.setSelection({b});
    s.line("EditCutters Cutters=#" + std::to_string(cs[0]) + " Cut=Off");
    CHECK(near(1e6 - volume(s.doc, b), both - 1000, 2e-3));
    CHECK(s.doc.find(cs[0]) != nullptr);
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{b});  // Cutters= leaves the selection
    CHECK(!dn::cutterRows(s.doc, {})[0].cutOn && dn::cutterRows(s.doc, {})[1].cutOn);
    CHECK(s.doc.undo());
    CHECK(near(1e6 - volume(s.doc, b), both, 1e-6));
    CHECK(s.doc.redo());
    CHECK(near(1e6 - volume(s.doc, b), both - 1000, 2e-3));
    s.line("EditCutters Cutters=#" + std::to_string(cs[0]) + " Cut=On");
    CHECK(near(1e6 - volume(s.doc, b), both, 1e-6));
    s.line("EditCutters Cutters=#" + std::to_string(cs[1]) + " Cut=Toggle");
    CHECK(near(1e6 - volume(s.doc, b), 1000, 2e-3));
    s.line("EditCutters Cutters=#" + std::to_string(cs[1]) + " Cut=Toggle");
    CHECK(near(1e6 - volume(s.doc, b), both, 1e-6));
    // Frame=Hide: the cutter hidden, the cut as it was.
    s.line("EditCutters Cutters=#" + std::to_string(cs[1]) + " Frame=Hide");
    CHECK(s.doc.find(cs[1])->hidden);
    CHECK(near(1e6 - volume(s.doc, b), both, 1e-6));
    CHECK(!dn::cutterRows(s.doc, {})[1].shown);
    CHECK(s.doc.undo());
    CHECK(!s.doc.find(cs[1])->hidden);
    CHECK(s.doc.redo());
    s.line("EditCutters Cutters=#" + std::to_string(cs[1]) + " Frame=Show");
    CHECK(!s.doc.find(cs[1])->hidden);
    // A hidden cutter moved still drives its cut; a cut switched off stays off when its cutter is made again.
    s.line("EditCutters Cutters=#" + std::to_string(cs[0]) + " Cut=Off");
    s.select(cs[0]);
    s.type({"EditCutters Depth=8"});
    CHECK(near(1e6 - volume(s.doc, b), both - 1000, 2e-3));
    s.line("EditCutters Cutters=#" + std::to_string(cs[0]) + " Cut=On");
    CHECK(near(1e6 - volume(s.doc, b), both + 600, 2e-3));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// A Slice's cut switched off: the target whole again and its piece hidden; on again both back.
TEST(dcutlist_slice_switch)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Mode=Slice Face=top Center=0,0 Size=20,20 Depth=10");
    const auto c = cutterOf(s.doc, b);
    dn::ObjectId piece = 0;
    for (const auto& o : s.doc.objects())
        if (o.name.find(".slice") != std::string::npos) piece = o.id;
    CHECK(piece != 0 && dn::cutterRows(s.doc, {}).size() == 1);
    s.line("EditCutters Cutters=#" + std::to_string(c) + " Cut=Off");
    CHECK(near(volume(s.doc, b), 1e6, 1e-6));
    CHECK(piece && s.doc.find(piece)->hidden);
    s.line("EditCutters Cutters=#" + std::to_string(c) + " Cut=On");
    CHECK(near(1e6 - volume(s.doc, b), 4000));
    CHECK(piece && !s.doc.find(piece)->hidden);
    // Deleted: the cutter, its layer and the piece gone.
    s.line("EditCutters Cutters=#" + std::to_string(c) + " Delete");
    CHECK(!s.doc.find(c) && !s.doc.find(piece));
    CHECK(near(volume(s.doc, b), 1e6, 1e-6));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// Rename, Duplicate (in place, a cut of its own that follows when moved), Delete (the cutter and its layer, one undo step).
TEST(dcutlist_rename_duplicate_delete)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=0,0 Size=20,10 Depth=5");
    const auto c = cutterOf(s.doc, b);
    s.line("EditCutters Cutters=#" + std::to_string(c) + " Name=\"front vent\"");
    CHECK(s.doc.find(c)->name == "front vent");
    s.line("EditCutters Cutters=#" + std::to_string(c) + " Duplicate");
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(cs.size() == 2 && booleanLayers(*s.doc.find(b)) == 2);
    if (cs.size() != 2) return;
    const auto d = cs[1];
    CHECK(s.doc.find(d)->name == "front vent-2");
    CHECK(dn::cutSpecOf(*s.doc.find(d)).has_value());
    CHECK(s.doc.selected() == std::vector<dn::ObjectId>{d});  // the copy selected, to be moved
    CHECK(near(1e6 - volume(s.doc, b), 1000));  // in place: the same pocket
    s.type({"Move", "0,0,0", "30,0,0"});
    CHECK(near(1e6 - volume(s.doc, b), 2000));  // moved: a second pocket
    s.line("EditCutters Cutters=#" + std::to_string(d) + " Delete");
    CHECK(!s.doc.find(d));
    CHECK(booleanLayers(*s.doc.find(b)) == 1);
    CHECK(near(1e6 - volume(s.doc, b), 1000));
    CHECK(s.doc.undo());  // one step: the cutter and its cut back
    CHECK(s.doc.find(d) && booleanLayers(*s.doc.find(b)) == 2);
    CHECK(near(1e6 - volume(s.doc, b), 2000));
    // The last cutter deleted: an ordinary object again.
    s.line("EditCutters Cutters=#" + std::to_string(c) + "," + std::to_string(d) + " Delete");
    CHECK(!s.doc.find(b)->modifiers && near(volume(s.doc, b), 1e6, 1e-6));
    if (testing::failed) std::printf("%s\n", s.said.c_str());
}

// ApplyCutters Cutters=: only that cut baked (the others stay live), one undo step; refused when a layer before it would
// give another shape in the other order.
TEST(dcutlist_apply_one)
{
    Session s;
    const auto b = s.box(0, 0, 100, 100, 100);
    s.cut(b, "DrawCut Face=top Center=-30,0 Size=10,10 Depth=5");
    s.cut(b, "DrawCut Face=top Center=0,0 Size=10,10 Depth=5");
    s.cut(b, "DrawCut Face=top Center=30,0 Size=10,10 Depth=5");
    const auto cs = dn::cuttersOf(s.doc, b);
    CHECK(cs.size() == 3);
    if (cs.size() != 3) return;
    s.line("ApplyCutters Cutters=#" + std::to_string(cs[1]));
    CHECK(booleanLayers(*s.doc.find(b)) == 2);
    CHECK(near(1e6 - volume(s.doc, b), 1500));
    CHECK(dn::cuttersOf(s.doc, b) == (std::vector<dn::ObjectId>{cs[0], cs[2]}));
    CHECK(s.doc.find(cs[1]) && dn::cutterRows(s.doc, {}).back().target == 0);  // kept, cutting nothing
    // The others still live: moved, they follow; the baked one does not.
    s.select(cs[1]);
    s.type({"Move", "0,0,0", "0,20,0"});
    CHECK(near(1e6 - volume(s.doc, b), 1500));
    CHECK(s.doc.undo());
    CHECK(s.doc.undo());
    CHECK(booleanLayers(*s.doc.find(b)) == 3);
    // A Join before a Cut: refused (the order matters).
    Session j;
    const auto jb = j.box(0, 0, 100, 100, 100);
    j.cut(jb, "DrawCut Mode=Join Face=top Center=0,0 Size=20,20 Depth=10");
    j.cut(jb, "DrawCut Face=top Center=0,0 Size=10,10 Depth=15");
    const auto jc = dn::cuttersOf(j.doc, jb);
    CHECK(jc.size() == 2);
    if (jc.size() == 2) {
        const double before = volume(j.doc, jb);
        j.said.clear();
        j.line("ApplyCutters Cutters=#" + std::to_string(jc[1]));
        CHECK(j.saidText("would give another shape"));
        CHECK(booleanLayers(*j.doc.find(jb)) == 2 && near(volume(j.doc, jb), before, 1e-6));
        j.line("ApplyCutters Cutters=#" + std::to_string(jc[0]) + " DeleteCutters=Yes");  // the first: no layer before it
        CHECK(booleanLayers(*j.doc.find(jb)) == 1 && near(volume(j.doc, jb), before, 1e-6) && !j.doc.find(jc[0]));
    }
    if (testing::failed) std::printf("%s\n%s\n", s.said.c_str(), j.said.c_str());
}
