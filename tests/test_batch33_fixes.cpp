// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 33C (docs/commands/ai_native_intents.md, section 2, card 33C; acceptance rows 10-13): what the third real score
// found. Where an object came from (only the objects a command used; the values used; options typed once), list_features
// (holes on a seam, radial patterns, keyways, windows and doors, a boss with a hole), one judgement of a mesh's
// manifoldness, check's capacity and a SubD's walls, Mesh DeleteInput, ArrayCrv AlignStart, MoveFace Free refused.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Features.h"
#include "core/ModelCheck.h"
#include "core/ModelingGuide.h"
#include "core/ObjectInfo.h"
#include "core/ToolsFiles.h"
#include "core/ViewImages.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::CommandFilePlayer player{run};
    std::vector<std::string> said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said.push_back(m); });
        player.onMessage([this](const std::string& m) { said.push_back(m); });
        run.onFinished([this](const std::string&) { player.commandEnded(true); });
        run.onCancelled([this](const std::string&) { player.commandEnded(false); });
    }
    // Plays the line; the command may still be waiting after it.
    void begin(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
    }
    bool line(const std::string& text)
    {
        said.clear();
        player.play(dn::commandFileLines(text), "test");
        return !player.playing() && player.stoppedAt() == -1 && !run.active();
    }
    dn::ObjectId newest() const
    {
        dn::ObjectId id = 0;
        for (const dn::Object& o : doc.objects()) id = std::max(id, o.id);
        return id;
    }
    bool saidPart(const std::string& part) const
    {
        return std::any_of(said.begin(), said.end(), [&](const std::string& s) { return s.find(part) != std::string::npos; });
    }
};

std::string text(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Text ? i->text : std::string();
}
double val(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Number ? i->number : -1e9;
}
bool flag(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    return i && i->kind == dn::Info::Kind::Bool && i->flag;
}
ON_3dVector vec(const dn::Info& row, const char* key)
{
    const dn::Info* i = row.get(key);
    if (!i || i->list.size() != 3) return ON_3dVector::UnsetVector;
    return ON_3dVector(i->list[0].number, i->list[1].number, i->list[2].number);
}
bool near(double a, double b, double t = 1e-3) { return std::abs(a - b) <= t; }
bool same(const ON_3dVector& a, const ON_3dVector& b) { return a.IsValid() && (a - b).Length() < 1e-3; }

std::vector<const dn::Info*> ofType(const dn::Info& list, const std::string& type)
{
    std::vector<const dn::Info*> out;
    if (const dn::Info* rows = list.get("features"))
        for (const dn::Info& r : rows->list)
            if (text(r, "type") == type) out.push_back(&r);
    return out;
}
void printFeatures(const dn::Info& list)
{
    if (const dn::Info* rows = list.get("features"))
        for (const dn::Info& r : rows->list) std::printf("      %s\n", r.json().c_str());
}

std::vector<dn::ObjectId> allIds(const dn::Document& doc)
{
    std::vector<dn::ObjectId> ids;
    for (const dn::Object& o : doc.objects()) ids.push_back(o.id);
    return ids;
}

}  // namespace

// Row 10: a Box left selected while Sphere runs (the window's panels read the selection whenever the model changes):
// the Sphere's made_by.from has no Box. A Dim after a Dim: none either.
TEST(b33_made_by_from_only_used)
{
    Session s;
    // As the window does: told of every change, it reads the selection (the gumball, the panels).
    size_t reads = 0;
    s.doc.setChangedCallback([&] { reads += s.doc.selected().size(); });
    CHECK(s.line("Box 0,0,0 10,10,0 10"));
    const dn::ObjectId box = s.newest();
    s.doc.setSelection({box});
    CHECK(s.line("Sphere 30,0,0 5"));
    const dn::Object* sphere = s.doc.find(s.newest());
    CHECK(sphere && sphere->id != box && sphere->madeBy && sphere->madeBy->command == "Sphere");
    CHECK(sphere && sphere->madeBy && sphere->madeBy->from.empty());
    CHECK(reads > 0);
    s.doc.setSelection({});
    CHECK(s.line("Dim 0,0,0 10,0,0 5,3,0"));
    const dn::ObjectId dim1 = s.newest();
    s.doc.setSelection({dim1});
    CHECK(s.line("Dim 0,0,0 0,10,0 -3,5,0"));
    const dn::Object* dim2 = s.doc.find(s.newest());
    CHECK(dim2 && dim2->id != dim1 && dim2->madeBy && dim2->madeBy->from.empty());
    // A command that does take the selection still records it.
    s.doc.setSelection({box});
    CHECK(s.line("Copy InPlace=Yes"));
    const dn::Object* copy = s.doc.find(s.newest());
    CHECK(copy && copy->madeBy && copy->madeBy->from.size() == 1);
}

// made_by's options are the values used (OffsetSubD Solid=Yes 3), and an option typed with the name is in the input once.
TEST(b33_made_by_options_used)
{
    Session s;
    CHECK(s.line("SubDPlane XFaces=2 YFaces=2 0,0,0 10,10,0"));
    s.doc.setSelection({s.newest()});
    CHECK(s.line("OffsetSubD Solid=Yes 3"));
    const dn::Object* shell = s.doc.find(s.newest());
    CHECK(shell && shell->madeBy && shell->madeBy->command == "OffsetSubD");
    std::string solid, distance;
    if (shell && shell->madeBy)
        for (const auto& [n, v] : shell->madeBy->options) {
            if (n == "Solid") solid = v;
            if (n == "Distance") distance = v;
        }
    std::printf("      OffsetSubD options: Solid=%s Distance=%s\n", solid.c_str(), distance.c_str());
    CHECK(solid == "Yes");
    CHECK(distance == "3");
    s.doc.setSelection({});
    CHECK(s.line("Helix Turns=8 0,0,0 0,0,40 10"));
    CHECK(!s.saidPart("is not an option here"));
    const dn::Object* helix = s.doc.find(s.newest());
    CHECK(helix && helix->madeBy && helix->madeBy->command == "Helix");
    int turns = 0;
    if (helix && helix->madeBy)
        for (const std::string& l : helix->madeBy->input) {
            std::printf("      Helix input: %s\n", l.c_str());
            if (l.find("Turns") != std::string::npos) ++turns;
        }
    CHECK(turns <= 1);
}

// Row 11: a shaft with 8 radial holes, one on the cylinder's seam (+X): 8 holes and one circular, radial pattern.
TEST(b33_features_radial_holes_on_seam)
{
    Session s;
    CHECK(s.line("Cylinder 0,0,0 20 40"));
    const dn::ObjectId shaft = s.newest();
    // The holes, given as clicks on the side at height 20 (the reference build of b29_15).
    s.begin("RoundHole Diameter=4 Depth=10 Direction=Normal");
    CHECK(s.run.active());
    for (int k = 0; k < 8; ++k) {
        const double a = k * ON_PI / 4;
        dn::Input in = dn::Input::pickedFace(shaft, 0, ON_3dPoint(20 * std::cos(a), 20 * std::sin(a), 20));
        // The side is face 0 of a fresh cylinder, and after each hole still the face round the axis: find it.
        const dn::Object* o = s.doc.find(shaft);
        const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
        for (int fi = 0; b && fi < b->m_F.Count(); ++fi) {
            ON_Cylinder c;
            if (b->m_F[fi].IsCylinder(&c, 1e-6) && std::abs(c.circle.Radius() - 20) < 1e-6) in.part = fi;
        }
        s.run.input(in);
    }
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(shaft);
    CHECK(o != nullptr);
    if (!o) return;
    const dn::Info list = dn::listFeatures(s.doc, *o);
    const auto holes = ofType(list, "hole");
    const auto patterns = ofType(list, "pattern");
    if (holes.size() != 8 || patterns.size() != 1) printFeatures(list);
    CHECK(holes.size() == 8);
    for (const dn::Info* h : holes) CHECK(near(val(*h, "diameter"), 4) && near(val(*h, "depth"), 10) && !flag(*h, "through"));
    CHECK(patterns.size() == 1);
    if (patterns.size() == 1) {
        CHECK(near(val(*patterns[0], "count"), 8));
        CHECK(text(*patterns[0], "arrangement") == "circular");
        CHECK(flag(*patterns[0], "radial"));
        CHECK(near(val(*patterns[0], "angle_step"), 45, 0.01));
        CHECK(same(vec(*patterns[0], "axis"), ON_3dVector(0, 0, 1)) || same(vec(*patterns[0], "axis"), ON_3dVector(0, 0, -1)));
    }
}

// The keyway of h_parts_06: 8 wide, 4 deep from the shaft's top, the way in straight down, 40 long along X.
TEST(b33_features_keyway)
{
    Session s;
    CHECK(s.line("Cylinder 0,0,0 15 120"));
    const dn::ObjectId shaft = s.newest();
    s.doc.setSelection({shaft});
    CHECK(s.line("Rotate3D 0,0,0 0,1,0 90"));
    CHECK(s.line("Box 40,-4,11 80,4,11 10"));
    const dn::ObjectId cutter = s.newest();
    s.doc.setSelection({shaft});
    s.run.typed("BooleanDifference");
    s.doc.setSelection({cutter});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(s.newest());  // the difference is a new object
    CHECK(o && ON_Brep::Cast(o->geometry.get()) && ON_Brep::Cast(o->geometry.get())->IsSolid());
    if (!o) return;
    const dn::Info list = dn::listFeatures(s.doc, *o);
    const auto keys = ofType(list, "keyway");
    if (keys.size() != 1) printFeatures(list);
    CHECK(keys.size() == 1);
    if (keys.size() == 1) {
        CHECK(near(val(*keys[0], "width"), 8, 0.01));
        CHECK(near(val(*keys[0], "depth"), 4, 0.01));
        CHECK(near(val(*keys[0], "length"), 40, 0.01));
        CHECK(same(vec(*keys[0], "into"), ON_3dVector(0, 0, -1)));
        CHECK(same(vec(*keys[0], "direction"), ON_3dVector(1, 0, 0)) || same(vec(*keys[0], "direction"), ON_3dVector(-1, 0, 0)));
    }
}

// o_arch_02: a wall with a window through it (into: through the wall, along Y) and a door cut up from the floor (a notch).
TEST(b33_features_window_and_door)
{
    Session s;
    CHECK(s.line("Box 0,0,0 4000,200,0 3000"));
    const dn::ObjectId wall = s.newest();
    CHECK(s.line("Box 2000,-10,900 3200,210,900 1200"));
    const dn::ObjectId window = s.newest();
    CHECK(s.line("Box 1000,-10,-10 1900,210,-10 2110"));
    const dn::ObjectId door = s.newest();
    s.doc.setSelection({wall});
    s.run.typed("BooleanDifference");
    s.doc.setSelection({window, door});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const dn::Object* o = s.doc.find(s.newest());
    CHECK(o != nullptr);
    if (!o) return;
    const dn::Info list = dn::listFeatures(s.doc, *o);
    const auto cutouts = ofType(list, "cutout");
    const auto notches = ofType(list, "notch");
    if (cutouts.size() != 1 || notches.size() != 1) printFeatures(list);
    CHECK(cutouts.size() == 1);
    if (cutouts.size() == 1) {
        const ON_3dVector into = vec(*cutouts[0], "into");
        CHECK(same(into, ON_3dVector(0, 1, 0)) || same(into, ON_3dVector(0, -1, 0)));
        CHECK(near(val(*cutouts[0], "depth"), 200, 0.01));
    }
    CHECK(notches.size() == 1);
    if (notches.size() == 1) {
        CHECK(near(val(*notches[0], "width"), 900, 0.01));
        CHECK(near(val(*notches[0], "height"), 2100, 0.01));
        CHECK(same(vec(*notches[0], "opens_to"), ON_3dVector(0, 0, -1)));
        const ON_3dVector into = vec(*notches[0], "into");
        CHECK(same(into, ON_3dVector(0, 1, 0)) || same(into, ON_3dVector(0, -1, 0)));
    }
}

// h_edit_06: a boss on a block with a hole through both: a boss and a hole, not one cutout.
TEST(b33_features_boss_with_hole)
{
    Session s;
    CHECK(s.line("Box 0,0,0 100,40,0 10"));
    const dn::ObjectId block = s.newest();
    CHECK(s.line("Cylinder 25,20,10 8 15"));
    s.doc.setSelection(allIds(s.doc));
    CHECK(s.line("BooleanUnion"));
    const dn::ObjectId solid = s.newest();
    (void)block;
    s.begin("RoundHole Diameter=6 Depth=Through Direction=Normal");
    const dn::Object* o = s.doc.find(solid);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    int top = -1;
    for (int fi = 0; b && fi < b->m_F.Count(); ++fi) {
        ON_Plane pl;
        if (b->m_F[fi].IsPlanar(&pl, 1e-6) && std::abs(pl.origin.z - 25) < 1e-6 && std::abs(std::abs(pl.zaxis.z) - 1) < 1e-9) top = fi;
    }
    CHECK(top >= 0);
    s.run.input(dn::Input::pickedFace(solid, top, ON_3dPoint(25, 20, 25)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    o = s.doc.find(solid);
    if (!o) return;
    const dn::Info list = dn::listFeatures(s.doc, *o);
    const auto holes = ofType(list, "hole");
    const auto bosses = ofType(list, "boss");
    if (holes.size() != 1 || bosses.size() != 1) printFeatures(list);
    CHECK(holes.size() == 1);
    CHECK(bosses.size() == 1);
    CHECK(ofType(list, "cutout").empty());
    if (holes.size() == 1) CHECK(near(val(*holes[0], "diameter"), 6) && flag(*holes[0], "through") && near(val(*holes[0], "depth"), 25));
    if (bosses.size() == 1) CHECK(near(val(*bosses[0], "diameter"), 16) && near(val(*bosses[0], "height"), 15));
}

// A mesh with an edge three faces share: check printable, MeshRepair and ExtractMeshEdges agree, and MeshRepair's mend
// is not ExtractMeshEdges (which only draws the edges).
TEST(b33_mesh_one_judgement)
{
    ON_Mesh m;
    // Three triangles on one edge (0,0,0)-(0,0,1), fanned out: a non-manifold edge.
    m.m_V.Append(ON_3fPoint(0, 0, 0));
    m.m_V.Append(ON_3fPoint(0, 0, 1));
    m.m_V.Append(ON_3fPoint(1, 0, 0));
    m.m_V.Append(ON_3fPoint(0, 1, 0));
    m.m_V.Append(ON_3fPoint(-1, -1, 0));
    const int faces[3][3] = {{0, 1, 2}, {1, 0, 3}, {0, 1, 4}};
    for (const auto& t : faces) {
        ON_MeshFace& f = m.m_F.AppendNew();
        f.vi[0] = t[0], f.vi[1] = t[1], f.vi[2] = f.vi[3] = t[2];
    }
    CHECK(m.IsValid());
    const dn::MeshRepairReport r = dn::meshRepairReport(m);
    CHECK(r.nonManifoldEdges == 1);
    bool namesExtract = false, namesWrap = false;
    for (const dn::RepairStep& st : dn::repairSteps(r)) {
        if (st.command == "ExtractMeshEdges") namesExtract = true;
        if (st.command == "ShrinkWrap") namesWrap = true;
    }
    CHECK(!namesExtract && namesWrap);
    dn::Document doc;
    const dn::ObjectId id = doc.add(m);
    dn::CheckRequest req;
    req.ids = {id};
    req.checks = {"printable"};
    const dn::Info c = dn::runChecks(doc, req);
    const std::string j = c.json();
    CHECK(j.find("not manifold: 1 edge") != std::string::npos);
}

// check capacity: an open-topped cup, inside radius 30, floor at 4, rim at 74.7355: 200 ml (h_check_02).
TEST(b33_check_capacity_cup)
{
    Session s;
    CHECK(s.line("Cylinder 0,0,0 34 74.7355"));
    const dn::ObjectId cup = s.newest();
    CHECK(s.line("Cylinder 0,0,4 30 80"));
    const dn::ObjectId inner = s.newest();
    s.doc.setSelection({cup});
    s.run.typed("BooleanDifference");
    s.doc.setSelection({inner});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    dn::CheckRequest req;
    req.ids = {s.newest()};  // the difference is a new object
    req.checks = {"capacity"};
    const auto t0 = std::chrono::steady_clock::now();
    const dn::Info c = dn::runChecks(s.doc, req);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const dn::Info* rows = c.get("results");
    if (!rows || rows->list.size() != 1) std::printf("      %s\n", c.json().c_str());
    CHECK(rows && rows->list.size() == 1);
    if (!rows || rows->list.empty()) return;
    const dn::Info& row = rows->list[0];
    const double v = val(row, "capacity");
    std::printf("      capacity %g (want %g), level %g, %.2f s\n", v, ON_PI * 900 * 70.7355, val(row, "fill_level"), secs);
    CHECK(std::abs(v - ON_PI * 900 * 70.7355) < 0.005 * ON_PI * 900 * 70.7355);
    CHECK(near(val(row, "fill_level"), 74.7355, 0.05));
    // A plain block holds nothing.
    CHECK(s.line("Box 100,0,0 120,20,0 10"));
    req.ids = {s.newest()};
    const dn::Info c2 = dn::runChecks(s.doc, req);
    const dn::Info* rows2 = c2.get("results");
    CHECK(rows2 && !rows2->list.empty() && near(val(rows2->list[0], "capacity"), 0));
}

// check wall on a closed SubD: measured on its smooth surface (it said "a SubD: make a copy a mesh" before).
TEST(b33_check_wall_subd)
{
    Session s;
    CHECK(s.line("SubDPlane XFaces=2 YFaces=2 0,0,0 40,40,0"));
    s.doc.setSelection({s.newest()});
    CHECK(s.line("OffsetSubD Solid=Yes 3"));
    const dn::ObjectId shell = s.newest();
    dn::CheckRequest req;
    req.ids = {shell};
    req.checks = {"wall"};
    const dn::Info c = dn::runChecks(s.doc, req);
    const dn::Info* rows = c.get("results");
    CHECK(rows && rows->list.size() == 1);
    if (!rows || rows->list.empty()) return;
    std::printf("      %s\n", rows->list[0].json().c_str());
    CHECK(rows->list[0].json().find("make a copy a mesh") == std::string::npos);
    // Measured on the smooth surface: no more than the net's 3, thinner where a 2 x 2 net's smooth surface pulls in at the
    // corners (about 0.7).
    const double t = val(rows->list[0], "thinnest");
    CHECK(t > 0.3 && t <= 3.01);
}

// Mesh DeleteInput=Yes leaves only the mesh; ArrayCrv AlignStart=Yes turns the item along the path.
TEST(b33_mesh_delete_input_arraycrv_align)
{
    Session s;
    CHECK(s.line("Box 0,0,0 10,10,0 5"));
    const dn::ObjectId box = s.newest();
    s.doc.setSelection({box});
    s.begin("Mesh DeleteInput=Yes");
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.find(box) == nullptr);
    int meshes = 0;
    for (const dn::Object& o : s.doc.objects())
        if (ON_Mesh::Cast(o.geometry.get())) ++meshes;
    CHECK(meshes == 1);

    Session a;
    // An item 4 long along X at the start of a path going up Y: aligned, its long side runs along Y.
    CHECK(a.line("Box 0,-1,0 4,1,0 1"));
    const dn::ObjectId item = a.newest();
    CHECK(a.line("Line 0,0,0 0,40,0"));
    const dn::ObjectId path = a.newest();
    a.doc.setSelection({item});
    a.begin("ArrayCrv AlignStart=Yes Orientation=Roadlike");
    a.run.input(dn::Input::pickedCurve(path, ON_3dPoint(0, 1, 0)));
    a.run.input(dn::Input::typed("3"));
    CHECK(!a.run.active());
    const dn::Object* o = a.doc.find(item);
    CHECK(o != nullptr);
    if (o) {
        const ON_BoundingBox bb = o->geometry->BoundingBox();
        std::printf("      item box %g..%g x %g..%g\n", bb.m_min.x, bb.m_max.x, bb.m_min.y, bb.m_max.y);
        CHECK(near(bb.m_max.y - bb.m_min.y, 4, 1e-6) && near(bb.m_max.x - bb.m_min.x, 2, 1e-6));
    }
    CHECK(a.doc.objects().size() == 4);
}

// MoveFace Direction=Free on a solid not bounded by planes: refused, and the command ends (it waited at the same prompt).
TEST(b33_moveface_free_refused_ends)
{
    Session s;
    CHECK(s.line("Cylinder 0,0,0 5 10"));
    const dn::ObjectId c = s.newest();
    s.begin("MoveFace Direction=Free");
    const dn::Object* o = s.doc.find(c);
    const auto* b = o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    int top = -1;
    for (int fi = 0; b && fi < b->m_F.Count(); ++fi) {
        ON_Plane pl;
        if (b->m_F[fi].IsPlanar(&pl, 1e-6) && pl.origin.z > 9) top = fi;
    }
    s.run.input(dn::Input::pickedFace(c, top, ON_3dPoint(0, 0, 10)));
    s.run.input(dn::Input::enter());
    s.run.input(dn::Input::typed("0,0,10"));
    s.said.clear();
    s.run.input(dn::Input::typed("0,0,12"));
    CHECK(!s.run.active());
}

// get_guide subd: the mesh_subd topic (a part of a topic's name finds it when only one topic has it).
TEST(b33_guide_topic_part)
{
    const dn::GuideTopic* t = dn::findGuideTopic("subd");
    CHECK(t && t->name == "mesh_subd");
    CHECK(dn::findGuideTopic("solids") && dn::findGuideTopic("solids")->name == "solids");
    CHECK(dn::findGuideTopic("no_such_topic") == nullptr);
}

namespace {
// The number of control points in a polysurface's surfaces, 3D edge curves and trims: how heavy it is.
size_t controlPoints(const ON_Brep& b)
{
    size_t n = 0;
    auto count = [](const ON_Object* g) -> size_t {
        if (const auto* s = ON_NurbsSurface::Cast(g)) return size_t(s->CVCount(0)) * size_t(s->CVCount(1));
        if (const auto* c = ON_NurbsCurve::Cast(g)) return size_t(c->CVCount());
        if (const auto* p = ON_PolyCurve::Cast(g)) return size_t(p->Count()) * 4;
        return 4;
    };
    for (int i = 0; i < b.m_S.Count(); ++i) n += count(b.m_S[i]);
    for (int i = 0; i < b.m_C3.Count(); ++i) n += count(b.m_C3[i]);
    for (int i = 0; i < b.m_C2.Count(); ++i) n += count(b.m_C2[i]);
    return n;
}
int rimEdge(const ON_Brep& b, double x, double y, double z, double r)
{
    for (int e = 0; e < b.m_E.Count(); ++e) {
        bool on = true;
        for (double t : {0.0, 0.3, 0.7}) {
            const ON_3dPoint p = b.m_E[e].PointAt(b.m_E[e].Domain().ParameterAt(t));
            if (std::abs(p.z - z) > 1e-6 || std::abs(std::hypot(p.x - x, p.y - y) - r) > 1e-4) on = false;
        }
        if (on) return e;
    }
    return -1;
}
}  // namespace

// Row 13 (h_edit_05): four MoveHole runs on a plate. Each took longer than the last over MCP (get_scene's box of the
// plate: 0.2 s, then 1.7, 3.0, 4.4, 5.7 s): every hole cut came back with its rims as NURBS of some 95 points (the
// Boolean's approximation of a plane meeting a cylinder), heavy to measure. They are true circles again: a move and the
// box after it take well under a second, and the plate stays as light as it started.
TEST(b33_movehole_stays_light)
{
    Session s;
    CHECK(s.line("Rectangle 0,0,0 140,30,0"));  // already 140 long (the task pushes the end face out first)
    for (double x : {20.0, 40.0, 60.0, 80.0, 100.0}) CHECK(s.line("Circle " + std::to_string(x) + ",15,0 3"));
    s.doc.setSelection(allIds(s.doc));
    CHECK(s.line("ExtrudeCrv Solid=Yes DeleteInput=Yes 5"));
    const dn::ObjectId plate = s.newest();
    auto brepNow = [&] {
        const dn::Object* o = s.doc.find(plate);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    };
    CHECK(brepNow() != nullptr);
    if (!brepNow()) return;
    const size_t start = controlPoints(*brepNow());
    double worst = 0;
    const double from[4] = {100, 80, 60, 40}, to[4] = {120, 95, 70, 45};
    for (int k = 0; k < 4; ++k) {
        const auto t0 = std::chrono::steady_clock::now();
        s.begin("MoveHole Copy=No");
        const int e = rimEdge(*brepNow(), from[k], 15, 5, 3);
        CHECK(e >= 0);
        s.run.input(dn::Input::pickedEdge(plate, e, ON_3dPoint(from[k] + 3, 15, 5)));
        if (s.run.active() && s.run.prompt().text.find("another hole") != std::string::npos) s.run.input(dn::Input::enter());
        s.run.input(dn::Input::typed(std::to_string(from[k]) + ",15,5"));
        s.run.input(dn::Input::typed(std::to_string(to[k]) + ",15,5"));
        CHECK(!s.run.active());
        const ON_BoundingBox box = dn::objectBox(s.doc, *s.doc.find(plate));
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        worst = std::max(worst, secs);
        std::printf("      move %d: %.2f s, faces %d, edges %d, control points %zu (at the start %zu), box x %g..%g\n", k + 1, secs,
                    brepNow()->m_F.Count(), brepNow()->m_E.Count(), controlPoints(*brepNow()), start, box.m_min.x, box.m_max.x);
    }
    CHECK(worst < 2.0);
    // Its rims' edges are true circles again; what is left is each moved hole's trims (the same for every move of it).
    const size_t after4 = controlPoints(*brepNow());
    CHECK(after4 < start + 4 * 450);
    s.begin("MoveHole Copy=No");
    s.run.input(dn::Input::pickedEdge(plate, rimEdge(*brepNow(), 45, 15, 5, 3), ON_3dPoint(48, 15, 5)));
    if (s.run.active() && s.run.prompt().text.find("another hole") != std::string::npos) s.run.input(dn::Input::enter());
    s.run.input(dn::Input::typed("45,15,5"));
    s.run.input(dn::Input::typed("50,15,5"));
    CHECK(!s.run.active());
    std::printf("      the same hole again: control points %zu (after four moves %zu)\n", controlPoints(*brepNow()), after4);
    CHECK(controlPoints(*brepNow()) <= after4 + 50);
}


// list_edges' "picked" after Crease (b29_02): the SubD edges a command changed the SubD with are let go when it is done;
// a selection command (SelSubDEdges reads the picked parts to add to them) keeps them.
TEST(b33_subd_parts_let_go_after_crease)
{
    Session s;
    CHECK(s.line("SubDBox XFaces=2 YFaces=2 ZFaces=2 0,0,0 10,10,0 10"));
    CHECK(s.line("SelAll"));
    CHECK(s.line("SelSubDEdges"));
    const size_t picked = s.doc.subdParts().size();
    CHECK(picked > 0);
    CHECK(s.line("Crease"));
    std::printf("      picked %zu, after Crease %zu\n", picked, s.doc.subdParts().size());
    CHECK(s.doc.subdParts().empty());
}
