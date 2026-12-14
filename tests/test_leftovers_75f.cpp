// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 75F (docs/commands/batch75_leftover_fixes.md, "12 月 4–5 日几张卡的遗留"): F01 block members' hidden flag in the
// 3dm, F06 edges of other objects while a modifier's edges are picked, F07 the modifier fillet on twisted shapes, F09
// ModifierParts' own words in a command line, F10 Deformable on the solid primitives, F18 Ctrl push/pull on a Sketch
// solid, F21 the time of a push on a Sketch object with many faces.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/Blocks.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Modifiers.h"
#include "core/Openings.h"
#include "core/Picking.h"
#include "core/SketchModel.h"
#include "core/SolidKernel.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "testing.h"
#include "timing.h"

namespace {
namespace fs = std::filesystem;
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) <= e * (1 + std::abs(b)); }

std::string tempFile(const char* name)
{
    // Card 56A: this test process's own temporary folder (the build folder was shared by runs at the same time).
    const fs::path dir = fs::temp_directory_path() / "test_files_75f";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return (dir / name).string();
}

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    dn::ObjectId box(double x0, double y0, double x1, double y1, double h)
    {
        for (const std::string& t : {std::string("Box"), std::to_string(x0) + "," + std::to_string(y0),
                                     std::to_string(x1) + "," + std::to_string(y1), std::to_string(h)})
            run.typed(t);
        return doc.objects().back().id;
    }
};

bool addLayer(dn::Document& doc, dn::ObjectId id, dn::ModKind k, std::vector<std::pair<std::string, std::string>> values = {})
{
    const dn::Object* o = doc.find(id);
    auto s = dn::stackOf(doc, *o);
    const auto input = dn::evaluateStack(*s, doc.absoluteTolerance(), true).geometry;
    dn::Modifier m = dn::defaultModifier(k, *input, ON_Plane::World_xy);
    m.id = "m" + std::to_string(s->nextId++);
    std::string why;
    for (const auto& [n, v] : values)
        if (!dn::setParam(m, n, v, &doc, why)) return false;
    s->layers.push_back(m);
    doc.beginUndo("add modifier");
    const bool ok = dn::applyStack(doc, id, s);
    doc.endUndo();
    return ok;
}

// ---- Sketch helpers (as tests/test_sketch_push_solid.cpp has them)
std::unique_ptr<ON_Brep> brepOf(const dn::SketchModel& m)
{
    auto g = m.toGeometry();
    if (g.size() != 1 || !ON_Brep::Cast(g[0].get())) return nullptr;
    return std::unique_ptr<ON_Brep>(static_cast<ON_Brep*>(g[0].release()));
}
double volume(const dn::SketchModel& m)
{
    auto b = brepOf(m);
    return b ? std::abs(dn::meshVolume(*b)) : -1;
}
bool solidOk(const dn::SketchModel& m)
{
    for (int e = 0; e < int(m.edges().size()); ++e)
        if (m.edges()[size_t(e)].alive && m.facesOfEdge(e).size() != 2) return false;
    auto b = brepOf(m);
    if (!b || !b->IsValid() || !b->IsSolid()) return false;
    return dn::openingsOf(*b).rims.empty();
}
bool edgeAlong(const dn::SketchModel& m, const ON_3dPoint& a, const ON_3dPoint& b)
{
    double covered = 0;
    const double L = a.DistanceTo(b);
    const ON_Line line(a, b);
    for (const auto& e : m.edges()) {
        if (!e.alive) continue;
        const ON_3dPoint p = m.point(e.v[0]), q = m.point(e.v[1]);
        if (line.MinimumDistanceTo(p) > 1e-6 || line.MinimumDistanceTo(q) > 1e-6) continue;
        double tp = 0, tq = 0;
        line.ClosestPointTo(p, &tp);
        line.ClosestPointTo(q, &tq);
        covered += std::abs(tq - tp) * L;
    }
    return near(covered, L, 1e-6);
}
dn::SketchModel block(const std::vector<ON_3dPoint>& footprint, double h)
{
    dn::SketchModel m(tol);
    m.addPolyline(footprint, true);
    m.pushPull(0, h);
    return m;
}
int edgesAtHeight(const dn::SketchModel& m, double z)
{
    int k = 0;
    for (const auto& e : m.edges())
        if (e.alive && std::abs(m.point(e.v[0]).z - z) < 1e-9 && std::abs(m.point(e.v[1]).z - z) < 1e-9) ++k;
    return k;
}
}  // namespace

// F01: a block member hidden (a DXF entity marked invisible) stays hidden through a .3dm saved and read again.
TEST(leftovers_75f_01_hidden_block_member_in_3dm)
{
    dn::Document doc;
    dn::BlockDefinition b;
    b.id = ON_CreateId();
    b.name = "Door";
    for (int i = 0; i < 2; ++i) {
        dn::BlockMember m;
        m.object.geometry = std::make_shared<ON_LineCurve>(P(0, i), P(5, i));
        m.object.hidden = i == 1;  // the second line invisible
        b.members.push_back(m);
    }
    doc.setBlock(b);
    dn::addInstance(doc, b.id, ON_Xform::IdentityTransformation);
    const std::string path = tempFile("hidden_member.3dm");
    CHECK(dn::write3dm(doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const dn::BlockDefinition* d = back.blockNamed("Door");
    CHECK(d && d->members.size() == 2);
    if (!d || d->members.size() != 2) return;
    CHECK(!d->members[0].object.hidden);
    CHECK(d->members[1].object.hidden);
    // Drawn as before: one piece (the hidden line is not drawn).
    CHECK(dn::blockPieces(back, back.objects().front()).size() == dn::blockPieces(doc, doc.objects().front()).size());
}

// F06: while a modifier's edges are picked, only that object's edges are offered (hover and click alike).
TEST(leftovers_75f_06_pick_only_the_layer_object)
{
    Session s;
    const auto a = s.box(0, 0, 10, 10, 5);
    const auto other = s.box(20, 0, 30, 10, 5);
    CHECK(addLayer(s.doc, a, dn::ModKind::Fillet, {{"Radius", "0.5"}}));
    s.run.start("ModifierParts", std::to_string(a) + " m1 Edges");
    CHECK(s.run.active());
    const auto& only = s.run.prompt().partsOf;
    CHECK(only.size() == 1 && only[0] == a);
    // Top view, 10 px per unit: the cursor on the other box's edge.
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const auto fromAbove = [](const ON_3dPoint& p) { return -p.z; };
    const ON_2dPoint onOther = top(P(25, 0)) + ON_2dVector(0, 2);
    CHECK(dn::pickEdge(s.doc, top, onOther, 6, fromAbove).id == other);
    CHECK(!dn::pickEdge(s.doc, top, onOther, 6, fromAbove, only));
    CHECK(dn::pickEdge(s.doc, top, top(P(5, 0)) + ON_2dVector(0, 2), 6, fromAbove, only).id == a);
    CHECK(!dn::pickBrepFace(s.doc, top, fromAbove, top(P(25, 5)), 6, only));
    CHECK(dn::pickBrepFace(s.doc, top, fromAbove, top(P(5, 5)), 6, only).id == a);
    s.run.input(dn::Input::escape());
}

// F09: `ModifierParts <id> <layer> <parameter>` written as one line (a command file, run_command): the words are the
// command's own arguments, not inputs given after it started.
// F07: the Fillet modifier on a strongly twisted box. Sophicfire's own kernel cannot finish the corners there
// (the two strips at a corner do not fully cross each other); it now says so, and which corner trouble it is,
// instead of "could not be cut at the ends". With OCCT (the app's Auto) the same edges round: see
// tests/occt/test_occt_leftovers_75f.cpp.
TEST(leftovers_75f_07_twisted_fillet_says_why)
{
    Session s;
    const auto id = s.box(0, 0, 4, 4, 20);
    CHECK(addLayer(s.doc, id, dn::ModKind::Twist, {{"Degrees", "40"}}));
    CHECK(addLayer(s.doc, id, dn::ModKind::Bend, {{"Degrees", "25"}}));
    const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    CHECK(b && b->m_F.Count() == 6);
    if (!b) return;
    std::vector<std::pair<double, int>> z;
    for (int i = 0; i < b->m_E.Count(); ++i) z.emplace_back(-b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).z, i);
    std::sort(z.begin(), z.end());
    std::vector<int> top;
    for (size_t k = 0; k < 4; ++k) top.push_back(z[k].second);
    const dn::EdgeRoundResult r = dn::roundEdges(*b, top, 0.3, false, s.doc.absoluteTolerance(), dn::SolidKernel::DNURBS);
    const std::string why = r.why.empty() ? std::string() : r.why.front();
    std::printf("  own kernel: %s\n", r.brep ? "rounded" : why.c_str());
    // Either it rounds, or it names the corner as the trouble (not the old bare message).
    CHECK(r.brep || why.find("corner") != std::string::npos);
    CHECK(why.find("could not be cut at the ends") == std::string::npos);
}

TEST(leftovers_75f_09_modifier_parts_words_as_arguments)
{
    Session s;
    const auto a = s.box(0, 0, 10, 10, 5);
    s.box(20, 0, 30, 10, 5);
    CHECK(addLayer(s.doc, a, dn::ModKind::Fillet, {{"Radius", "0.5"}}));
    s.doc.setSelection({});
    dn::CommandFilePlayer player(s.run);
    player.play(dn::commandFileLines("ModifierParts " + std::to_string(a) + " m1 Edges\n"), "test");
    CHECK(s.run.active() && s.run.runningName() == "ModifierParts");
    CHECK(s.run.preview(ON_3dPoint::Origin).readout == "0 edges");  // no edge 1 toggled by a word
    CHECK(player.stopReason().empty());
    s.run.input(dn::Input::escape());
    // Typed into the runner whole (no command running): the same.
    s.run.typed("ModifierParts " + std::to_string(a) + " m1 Edges");
    CHECK(s.run.active() && s.run.preview(ON_3dPoint::Origin).readout == "0 edges");
    s.run.input(dn::Input::escape());
}

// F10: the solid primitives built on a circle do not offer Deformable (a deformable circle is a curve of Circle's own);
// what the prompt offers, describe_command shows and Name=Value takes agree.
TEST(leftovers_75f_10_no_deformable_on_solid_primitives)
{
    for (const char* name : {"Cylinder", "Cone", "TruncatedCone", "Tube", "Torus", "MeshCylinder", "MeshCone",
                             "MeshTruncatedCone", "MeshTorus", "SubDCylinder", "SubDCone", "SubDTruncatedCone", "SubDTorus"}) {
        Session s;
        s.run.typed(name);
        CHECK(s.run.active());
        bool offered = false;
        for (const auto& o : s.run.prompt().options) offered = offered || o.name == "Deformable" || o.name == "PointCount";
        if (offered) std::printf("  %s still offers Deformable\n", name);
        CHECK(!offered);
        s.run.input(dn::Input::escape());
    }
    // Circle itself keeps it.
    Session c;
    c.run.typed("Circle");
    bool offered = false;
    for (const auto& o : c.run.prompt().options) offered = offered || o.name == "Deformable";
    CHECK(offered);
}

// F18: Ctrl (keep the start face) on a closed Sketch solid works as a solid too: faces it crosses are cut; the old face's
// edges stay as a ring; faces keep their indices.
TEST(leftovers_75f_18_keep_start_cuts_like_a_solid)
{
    // The box top, Ctrl + 5: as before, 10 faces and the ring at 10.
    {
        auto m = block({P(0, 0), P(10, 0), P(10, 10), P(0, 10)}, 10);
        const int bottom = m.faceAt(P(5, 5, 0));
        const int topF = m.faceAt(P(5, 5, 10));
        const auto r = m.pushPull(topF, 5, true);
        CHECK(r.ok && solidOk(m) && m.faceCount() == 10 && edgesAtHeight(m, 10) == 4 && edgesAtHeight(m, 15) == 4);
        CHECK(near(volume(m), 1500, 1e-6));
        CHECK(r.face == topF && m.faceAt(P(5, 5, 15)) == topF && m.faceAt(P(5, 5, 0)) == bottom);
    }
    // A U-shaped block: a rectangle inside one arm pulled out with Ctrl across the gap and through the other arm: cut
    // where it goes in and out, nothing left inside, the rectangle's edges stay on the arm it started from.
    {
        auto m = block({P(0, 0), P(30, 0), P(30, 30), P(20, 30), P(20, 10), P(10, 10), P(10, 30), P(0, 30)}, 10);
        m.addPolyline({P(10, 15, 3), P(10, 20, 3), P(10, 20, 6), P(10, 15, 6)}, true);
        const int f = m.faceAt(P(10, 17, 4));
        const int bottom = m.faceAt(P(5, 5, 0));
        const auto r = m.pushPull(f, 25, true);
        CHECK(r.ok && solidOk(m) && near(volume(m), 7000 + 10 * 5 * 3 + 5 * 5 * 3, 1e-6));
        CHECK(edgeAlong(m, P(20, 15, 3), P(20, 20, 3)) && edgeAlong(m, P(30, 15, 6), P(30, 20, 6)));
        CHECK(m.faceAt(P(20, 17, 4)) < 0 && m.faceAt(P(30, 17, 4)) < 0);
        CHECK(r.face == f && near(m.faceCenter(r.face).x, 35));
        CHECK(edgeAlong(m, P(10, 15, 3), P(10, 20, 3)) && edgeAlong(m, P(10, 15, 6), P(10, 20, 6)));  // the ring
        CHECK(m.faceAt(P(5, 5, 0)) == bottom);
    }
    // Pushed in with Ctrl through a box from its east side: a hole, no tail, no doubled bottom.
    {
        auto m = block({P(0, 0), P(100, 0), P(100, 60), P(0, 60)}, 40);
        m.addPolyline({P(100, 20, 0), P(100, 40, 0), P(100, 40, 15), P(100, 20, 15)}, true);
        const int f = m.faceAt(P(100, 30, 7));
        const auto r = m.pushPull(f, -150, true);
        CHECK(r.ok && r.through && solidOk(m) && near(volume(m), 240000 - 20 * 15 * 100, 1e-6));
        CHECK(m.boundingBox().m_min.x > -tol && m.faceAt(P(50, 30, 0)) < 0);
    }
}

// F21: a push on a Sketch solid with many faces (a box 100 x 100 x 20 whose top is a grid of k x k cells): timed.
namespace {
dn::SketchModel gridBox(int k)
{
    dn::SketchModel m(tol);
    const double c = 100.0 / k, h = 20;
    for (int i = 0; i < k; ++i)
        for (int j = 0; j < k; ++j)
            m.addFaceRaw({P(i * c, j * c, h), P((i + 1) * c, j * c, h), P((i + 1) * c, (j + 1) * c, h), P(i * c, (j + 1) * c, h)}, {},
                         ON_3dVector::ZAxis);
    // The sides: their top runs through every grid point.
    auto side = [&](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dVector& n) {
        std::vector<ON_3dPoint> loop{a, b};
        for (int i = k; i >= 0; --i) loop.push_back(a + (b - a) * (double(i) / k) + ON_3dVector(0, 0, h));
        m.addFaceRaw(loop, {}, n);
    };
    side(P(0, 0), P(100, 0), -ON_3dVector::YAxis);
    side(P(100, 0), P(100, 100), ON_3dVector::XAxis);
    side(P(100, 100), P(0, 100), ON_3dVector::YAxis);
    side(P(0, 100), P(0, 0), -ON_3dVector::XAxis);
    m.addFaceRaw({P(0, 0), P(100, 0), P(100, 100), P(0, 100)}, {}, -ON_3dVector::ZAxis);
    return m;
}
}  // namespace

TEST(leftovers_75f_21_push_on_many_faces_timed)
{
    for (int k : {22, 44, 70}) {
        testing::Stopwatch build;
        auto m = gridBox(k);
        const double buildS = build.wall();
        const int faces = m.faceCount();
        CHECK(solidOk(m) && near(volume(m), 200000, 1e-6));
        const double cell = 100.0 / k;
        const ON_3dPoint mid(cell * (k / 2 + 0.5), cell * (k / 2 + 0.5), 20);
        auto in = m, out = m;
        testing::Stopwatch w1;
        const auto r1 = in.pushPull(in.faceAt(mid), -5);
        const double tIn = w1.wall();
        const bool quickIn = w1.within(0.15, "push in");
        testing::Stopwatch w2;
        const auto r2 = out.pushPull(out.faceAt(mid), 5);
        const double tOut = w2.wall();
        const bool quickOut = w2.within(0.15, "pull out");
        std::printf("  %d faces (grid %d, made in %.0f ms): push in %.0f ms, pull out %.0f ms\n", faces, k, 1000 * buildS,
                    1000 * tIn, 1000 * tOut);
        CHECK(r1.ok && r2.ok && solidOk(in) && solidOk(out));
        CHECK(near(volume(in), 200000 - cell * cell * 5, 1e-6) && near(volume(out), 200000 + cell * cell * 5, 1e-6));
        CHECK(in.faceCount() == faces + 4 && out.faceCount() == faces + 4);
        if (faces <= 2100) {
            CHECK(quickIn);
            CHECK(quickOut);
        }
    }
}
