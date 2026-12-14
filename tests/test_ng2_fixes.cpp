// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Node editor fix round, card N-G2 (docs/commands/node_editor_gh.md, 修正轮): commands and geometry the scoring found
// wrong. Plane / Rectangle 3Point through three points (and intent cut_plane with upright planes), relations' contact
// areas, Boundary Surfaces with a hole crossing the outline and with Voronoi cells, Mesh Brep's Max Edge on a flat
// face, Loft of sphere sections and of smooth ellipses, Revolve's message.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/DivideCreases.h"
#include "core/Loft.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/ObjectDesign.h"
#include "core/SurfaceTools.h"
#include "core/ToolsFiles.h"
#include "core/nodes/Evaluator.h"
#include "core/nodes/NodeKinds.h"
#include "testing.h"
#include "timing.h"

using namespace dn;

namespace {

bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) <= tol; }

struct Session {
    Document doc;
    CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<std::string> in)
    {
        for (const std::string& t : in) run.typed(t);
    }
    const ON_Brep* lastBrep() const { return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get()); }
};

bool hasVertex(const ON_Brep& b, const ON_3dPoint& p, double tol = 1e-6)
{
    for (int i = 0; i < b.m_V.Count(); ++i)
        if (b.m_V[i].point.DistanceTo(p) < tol) return true;
    return false;
}

// A node run on its own: the kind, its inputs by name.
struct NodeRun {
    std::unique_ptr<nodes::Graph> g;
    nodes::NodeId id = 0;
    std::string error;
    std::vector<std::string> warnings;
    const nodes::Data& out(size_t i) const { return g->state(id)->outputs[i]; }
};
NodeRun runNode(const char* key, const std::map<std::string, nodes::Data>& set)
{
    NodeRun r;
    r.g = std::make_unique<nodes::Graph>();
    Document model;
    nodes::EvalContext ctx;
    ctx.model = &model;
    nodes::Evaluator ev(*r.g);
    r.id = r.g->add(key);
    for (const auto& [n, d] : set) r.g->setValue(r.id, n, d);
    ev.runAll(ctx);
    if (const nodes::NodeState* s = r.g->state(r.id)) {
        r.error = s->error;
        r.warnings = s->warnings;
    }
    return r;
}
nodes::Data geo(ON_Geometry* g) { return {nodes::Value::geometry(nodes::Value::Geometry(g))}; }

std::unique_ptr<ON_Brep> boxBrep(const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    ON_3dPoint c[8] = {ON_3dPoint(lo.x, lo.y, lo.z), ON_3dPoint(hi.x, lo.y, lo.z), ON_3dPoint(hi.x, hi.y, lo.z), ON_3dPoint(lo.x, hi.y, lo.z),
                       ON_3dPoint(lo.x, lo.y, hi.z), ON_3dPoint(hi.x, lo.y, hi.z), ON_3dPoint(hi.x, hi.y, hi.z), ON_3dPoint(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

}  // namespace

// ---- 1. Plane 3Point goes through its three points; intent cut_plane with upright and slanted planes ----

TEST(ng2_plane_3point_upright)
{
    // The third point straight above the edge: an upright plane (it said "no width or length").
    Session s;
    s.type({"Plane", "3Point", "0,-10,-5", "0,10,-5", "0,10,15"});
    const ON_Brep* b = s.lastBrep();
    CHECK(!s.run.active() && b && b->m_F.Count() == 1);
    if (b) {
        CHECK(near(brepArea(*b).value, 400));
        CHECK(hasVertex(*b, ON_3dPoint(0, 10, 15)) && hasVertex(*b, ON_3dPoint(0, -10, 15)));
        CHECK(near(b->BoundingBox().Diagonal().x, 0));
    }
    // A slanted third point: the plane holds all three.
    Session t;
    t.type({"Plane", "3Point", "0,0,0", "10,0,0", "0,3,4"});
    const ON_Brep* c = t.lastBrep();
    CHECK(c && near(brepArea(*c).value, 50) && hasVertex(*c, ON_3dPoint(10, 3, 4)) && hasVertex(*c, ON_3dPoint(0, 3, 4)));
    // Rectangle 3Point the same.
    Session r;
    r.type({"Rectangle", "3Point", "5,0,0", "5,8,0", "5,8,6"});
    CHECK(!r.run.active() && r.doc.objects().size() == 1);
    if (!r.doc.objects().empty()) {
        const ON_BoundingBox bb = r.doc.objects().front().geometry->BoundingBox();
        CHECK(near(bb.Min().x, 5) && near(bb.Max().x, 5) && near(bb.Max().z, 6) && near(bb.Max().y, 8));
    }
    // A third point on the edge's line still has no width.
    Session v;
    v.type({"Plane", "3Point", "0,0,0", "0,0,10", "0,0,5"});
    CHECK(v.run.active() && v.doc.objects().empty());
}

// ---- 2. relations: the contact area of a small face on a large one ----

TEST(ng2_relations_contact_area)
{
    // o_asm_02: a 1400 x 800 x 30 top at z 720, a 60 x 60 leg under it, a 1200 x 20 x 100 apron under it.
    Document doc;
    const ObjectId top = doc.add(*boxBrep(ON_3dPoint(0, 0, 720), ON_3dPoint(1400, 800, 750)));
    const ObjectId leg = doc.add(*boxBrep(ON_3dPoint(40, 40, 0), ON_3dPoint(100, 100, 720)));
    const ObjectId apron = doc.add(*boxBrep(ON_3dPoint(100, 40, 620), ON_3dPoint(1300, 60, 720)));
    const ObjectId shortApron = doc.add(*boxBrep(ON_3dPoint(40, 100, 620), ON_3dPoint(60, 700, 720)));
    auto areaOf = [&](ObjectId a, ObjectId b) {
        const Info r = relations(doc, {a, b}, 0.01);
        const Info* pairs = r.get("pairs");
        if (!pairs || pairs->list.empty()) return -1.0;
        const Info* c = pairs->list[0].get("contacts");
        if (!c || c->list.size() != 1) return -2.0;
        return c->list[0].get("area")->number;
    };
    CHECK(near(areaOf(top, leg), 3600, 1));
    CHECK(near(areaOf(top, apron), 24000, 1));
    CHECK(near(areaOf(top, shortApron), 12000, 1));
    CHECK(near(areaOf(leg, apron), 20 * 100, 1));
    // Two faces overlapping in part: a 100 x 100 block half over the edge of a 200 x 200 slab: 50 x 100.
    Document d2;
    const ObjectId slab = d2.add(*boxBrep(ON_3dPoint(0, 0, -10), ON_3dPoint(200, 200, 0)));
    const ObjectId over = d2.add(*boxBrep(ON_3dPoint(150, 50, 0), ON_3dPoint(250, 150, 30)));
    const Info r = relations(d2, {slab, over}, 0.01);
    const Info* c = r.get("pairs")->list[0].get("contacts");
    CHECK(c && c->list.size() == 1 && near(c->list[0].get("area")->number, 5000, 100));
}

// ---- 3. Boundary Surfaces / PlanarSrf ----

TEST(ng2_planar_hole_crossing_outline)
{
    // A 200 x 200 square with 8 round holes; one of them crosses the square's edge.
    std::vector<std::unique_ptr<ON_Curve>> owned;
    ON_Polyline sq;
    for (const ON_3dPoint& p : {ON_3dPoint(0, 0, 0), ON_3dPoint(200, 0, 0), ON_3dPoint(200, 200, 0), ON_3dPoint(0, 200, 0), ON_3dPoint(0, 0, 0)})
        sq.Append(p);
    owned.push_back(std::make_unique<ON_PolylineCurve>(sq));
    const ON_3dPoint centres[8] = {ON_3dPoint(40, 40, 0),  ON_3dPoint(100, 40, 0),  ON_3dPoint(160, 40, 0), ON_3dPoint(40, 100, 0),
                                   ON_3dPoint(100, 100, 0), ON_3dPoint(160, 100, 0), ON_3dPoint(40, 160, 0), ON_3dPoint(195, 160, 0)};
    for (const ON_3dPoint& c : centres) owned.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(c, 11)));
    std::vector<const ON_Curve*> cs;
    for (const auto& c : owned) cs.push_back(c.get());
    PlanarSurfaces ps = planarSurfaces(cs, ON_3dVector::ZAxis, 0.001);
    // The square keeps its 7 holes; the crossing circle is its own surface, and is reported.
    size_t holed = 0;
    for (const auto& b : ps.breps)
        if (b->m_F.Count() == 1 && b->m_F[0].LoopCount() == 8) ++holed;
    CHECK(holed == 1);
    CHECK(ps.breps.size() == 2);
    CHECK(ps.crossing.size() == 1 && ps.crossing[0] == 8);
    // The node says so.
    nodes::Data in;
    for (const auto& c : owned) in.push_back(nodes::Value::geometry(nodes::Value::Geometry(c->Duplicate())));
    const NodeRun n = runNode("sf.boundary", {{"Curves", in}});
    CHECK(n.error.empty() && n.out(0).size() == 2);
    bool said = false;
    for (const auto& w : n.warnings) said = said || w.find("crosses") != std::string::npos;
    CHECK(said);
    // PlanarSrf says so too.
    Session s;
    std::vector<ObjectId> ids;
    for (const auto& c : owned) ids.push_back(s.doc.add(*c));
    s.doc.setSelection(ids);
    s.type({"PlanarSrf"});
    CHECK(s.said.find("crosses another") != std::string::npos);
}

TEST(ng2_planar_voronoi_cells)
{
    // 1-17: 200 Voronoi cells of a 40 x 40 square (seed 1): every cell makes a surface.
    nodes::Data rect;
    {
        const NodeRun r = runNode("curve.rect", {{"X Size", {nodes::Value::number(40)}}, {"Y Size", {nodes::Value::number(40)}}});
        rect = r.out(0);
    }
    const NodeRun pop = runNode("pop.2d", {{"Region", rect}, {"Count", {nodes::Value::integer(200)}}, {"Seed", {nodes::Value::integer(1)}}});
    const NodeRun vor = runNode("mesh.voronoi", {{"Points", pop.out(0)}, {"Boundary", rect}});
    const nodes::Data& cells = vor.out(0);
    CHECK(cells.size() == 200);
    int made = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        const auto* g = cells[i].asGeometry();
        const ON_Curve* c = g && *g ? ON_Curve::Cast(g->get()) : nullptr;
        if (!c) continue;
        PlanarSurfaces ps = planarSurfaces({c}, ON_3dVector::ZAxis, 0.001);
        if (ps.breps.size() == 1) ++made;
        else {
            std::printf("  cell %zu: %zu surfaces (open %zu, self-crossing %zu, spans %d)\n", i, ps.breps.size(), ps.open, ps.selfCrossing,
                        c->SpanCount());
        }
    }
    CHECK(made == 200);
}

// ---- 4. Mesh Brep: Max Edge on a flat face with holes; Density's range named ----

TEST(ng2_mesh_brep_flat_max_edge)
{
    // wd02: a 40 x 40 plate with 4 round holes, Max Edge 2: inner points, no side longer than about 2, no fan.
    std::vector<std::unique_ptr<ON_Curve>> owned;
    ON_Polyline sq;
    for (const ON_3dPoint& p : {ON_3dPoint(-20, -20, 0), ON_3dPoint(20, -20, 0), ON_3dPoint(20, 20, 0), ON_3dPoint(-20, 20, 0), ON_3dPoint(-20, -20, 0)})
        sq.Append(p);
    owned.push_back(std::make_unique<ON_PolylineCurve>(sq));
    for (const ON_3dPoint& c : {ON_3dPoint(-10, -10, 0), ON_3dPoint(10, -10, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(-10, 10, 0)})
        owned.push_back(std::make_unique<ON_ArcCurve>(ON_Circle(c, 4)));
    std::vector<const ON_Curve*> cs;
    for (const auto& c : owned) cs.push_back(c.get());
    PlanarSurfaces ps = planarSurfaces(cs, ON_3dVector::ZAxis, 0.001);
    CHECK(ps.breps.size() == 1);
    if (ps.breps.size() != 1) return;
    const ON_Brep& plate = *ps.breps[0];
    MeshSettings s = meshQuality(plate, 1);
    s.maxEdge = 2;
    const ON_Mesh m = closedMesh(plate, s);
    CHECK(m.m_F.Count() > 400);
    // Points inside the plate, away from its outline and holes.
    int inner = 0;
    for (int i = 0; i < m.m_V.Count(); ++i) {
        const ON_3dPoint p = m.m_V[i];
        bool nearHole = false;
        for (const ON_3dPoint& c : {ON_3dPoint(-10, -10, 0), ON_3dPoint(10, -10, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(-10, 10, 0)})
            nearHole = nearHole || p.DistanceTo(c) < 4.5;
        if (std::abs(p.x) < 19.5 && std::abs(p.y) < 19.5 && !nearHole) ++inner;
    }
    CHECK(inner > 100);
    // No long sides: none much over Max Edge; and no vertex in a great many triangles (a fan).
    double longest = 0;
    std::vector<int> uses(size_t(m.m_V.Count()), 0);
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        for (int k = 0; k < 3; ++k) {
            longest = std::max(longest, ON_3dPoint(m.m_V[mf.vi[k]]).DistanceTo(m.m_V[mf.vi[(k + 1) % 3]]));
            ++uses[size_t(mf.vi[k])];
        }
    }
    CHECK(longest < 2 * 1.6);
    CHECK(*std::max_element(uses.begin(), uses.end()) < 12);
    // The area is the plate's.
    double area = 0;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        area += 0.5 * ON_CrossProduct(ON_3dPoint(m.m_V[mf.vi[1]]) - ON_3dPoint(m.m_V[mf.vi[0]]),
                                      ON_3dPoint(m.m_V[mf.vi[2]]) - ON_3dPoint(m.m_V[mf.vi[0]]))
                          .Length();
    }
    CHECK(near(area, brepArea(plate).value, 0.01 * area));
    // Normals all up (the plate faces +z).
    bool up = true;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        up = up && ON_CrossProduct(ON_3dPoint(m.m_V[mf.vi[1]]) - ON_3dPoint(m.m_V[mf.vi[0]]),
                                   ON_3dPoint(m.m_V[mf.vi[2]]) - ON_3dPoint(m.m_V[mf.vi[0]])).z > 0;
    }
    CHECK(up);
    // Without Max Edge: as before, the outline's points only.
    const ON_Mesh plain = closedMesh(plate, meshQuality(plate, 1));
    CHECK(plain.m_F.Count() > 0 && plain.m_V.Count() < m.m_V.Count());
    // The node: Density out of range names Density.
    const NodeRun bad = runNode("mesh.from_brep", {{"Geometry", geo(new ON_Brep(plate))}, {"Density", {nodes::Value::integer(5)}}});
    CHECK(bad.error.find("Density") != std::string::npos);
    const NodeRun good = runNode("mesh.from_brep", {{"Geometry", geo(new ON_Brep(plate))}, {"Max Edge", {nodes::Value::number(2)}}});
    CHECK(good.error.empty() && good.out(0).size() == 1);
}

// ---- 5. Loft: sphere sections; smooth ellipses in one surface ----

TEST(ng2_loft_sphere_sections)
{
    // wd04: horizontal sections of a sphere (6 and 21 of them) loft.
    const NodeRun sph = runNode("sf.sphere", {{"Radius", {nodes::Value::number(50)}}});
    CHECK(sph.out(0).size() == 1);
    for (int count : {3, 6, 11, 21}) {
        std::vector<std::unique_ptr<ON_Curve>> owned;
        for (int i = 0; i < count; ++i) {
            const double z = -45 + 90.0 * i / (count - 1);
            const NodeRun cut = runNode("x.brep_plane", {{"Shape", sph.out(0)}, {"Plane", {nodes::Value::plane(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis))}}});
            for (const auto& v : cut.out(0))
                if (const auto* g = v.asGeometry(); g && *g)
                    if (const ON_Curve* c = ON_Curve::Cast(g->get())) owned.emplace_back(c->DuplicateCurve());
        }
        CHECK(owned.size() == size_t(count));
        std::vector<const ON_Curve*> cs;
        for (const auto& c : owned) cs.push_back(c.get());
        const LoftResult r = loftCurves(cs, LoftStyle::Normal, false, 0.001);
        if (!r.brep) std::printf("  %d sphere sections: %s\n", count, r.error.c_str());
        CHECK(r.brep && r.brep->IsValid());
        // Not heavy: rebuilt sections share one knot vector (the 30-60 piece sections had up to 181 points each).
        if (r.brep) {
            const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(r.brep->m_S[0]);
            CHECK(ns && ns->CVCount(0) * ns->CVCount(1) <= 300 * (count + 2));
        }
    }
}

TEST(ng2_loft_smooth_ellipses)
{
    // a_fluid_01 / 05: ellipses of different proportions, turned, stacked: one smooth surface, not 2-10 faces.
    std::vector<std::unique_ptr<ON_Curve>> owned;
    const double rx[4] = {16000, 13000, 9000, 6000}, ry[4] = {9000, 8000, 6500, 3000}, turn[4] = {0, 0.3, 0.7, 1.1};
    for (int i = 0; i < 4; ++i) {
        ON_Plane pl(ON_3dPoint(0, 0, 12000.0 * i), ON_3dVector::ZAxis);
        pl.Rotate(turn[i], ON_3dVector::ZAxis);
        const ON_Ellipse e(pl, rx[i], ry[i]);
        auto n = std::make_unique<ON_NurbsCurve>();
        e.GetNurbForm(*n);
        owned.push_back(std::move(n));
    }
    Session s;
    std::vector<ObjectId> ids;
    for (const auto& c : owned) ids.push_back(s.doc.add(*c));
    s.doc.setSelection(ids);
    s.type({"Loft"});
    s.run.input(Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b->m_F.Count() == 1);
    CHECK(s.said.find("corners") == std::string::npos);
    // The loft still passes through the sections.
    if (b) {
        const ON_BoundingBox bb = b->BoundingBox();
        CHECK(near(bb.Min().z, 0, 1) && near(bb.Max().z, 36000, 1));
    }
    // Real corners still divide: rectangles of different proportions.
    Session t;
    std::vector<ObjectId> rs;
    for (int i = 0; i < 2; ++i) {
        ON_Polyline pl;
        const double a = 10 + 5 * i, c = 6 - 2 * i, z = 10.0 * i;
        for (const ON_3dPoint& p : {ON_3dPoint(-a, -c, z), ON_3dPoint(a, -c, z), ON_3dPoint(a, c, z), ON_3dPoint(-a, c, z), ON_3dPoint(-a, -c, z)})
            pl.Append(p);
        rs.push_back(t.doc.add(ON_PolylineCurve(pl)));
    }
    t.doc.setSelection(rs);
    t.type({"Loft"});
    t.run.input(Input::enter());
    const ON_Brep* q = t.lastBrep();
    CHECK(q && q->m_F.Count() == 4 && t.said.find("corners") != std::string::npos);
}

// ---- 6. Revolve says what it made ----

TEST(ng2_revolve_message)
{
    // b27_04: a joined profile (a base line and a smooth wall) makes a polysurface of two faces.
    Session s;
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(30, 0, 0)));
    ON_3dPoint cv[4] = {ON_3dPoint(30, 0, 0), ON_3dPoint(45, 0, 30), ON_3dPoint(15, 0, 60), ON_3dPoint(25, 0, 90)};
    ON_NurbsCurve wall(3, false, 4, 4);
    for (int i = 0; i < 4; ++i) wall.SetCV(i, cv[i]);
    wall.MakeClampedUniformKnotVector();
    pc.Append(wall.Duplicate());
    const ObjectId id = s.doc.add(pc);
    s.doc.setSelection({id});
    s.type({"Revolve", "0,0,0", "0,0,10", "360"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b->m_F.Count() == 2);
    CHECK(s.said.find("1 polysurface made") != std::string::npos);
    CHECK(s.said.find("1 surface made") == std::string::npos);
}

TEST(ng2_loft_tower_ellipses_quick)
{
    // a_fluid_05: six Deformable (cubic) ellipses over 40 m. The loft is quick and one surface.
    Session s;
    CommandFilePlayer player{s.run};
    s.run.onFinished([&](const std::string&) { player.commandEnded(true); });
    s.run.onCancelled([&](const std::string&) { player.commandEnded(false); });
    for (const char* line : {"Ellipse Deformable=Yes 0,0,0 11000,0,0 -0,7000,0", "Ellipse Deformable=Yes 0,0,16000 11276.3114,4104.2417,16000 -2736.1611,7517.541,16000",
            "Ellipse Deformable=Yes 0,0,30000 7660.4444,6427.8761,30000 -5463.6947,6511.3778,30000",
            "Ellipse Deformable=Yes 0,0,36000 5785.0885,6894.4,36000 -5745.3333,4820.9071,36000",
            "Ellipse Deformable=Yes 0,0,39000 4015.0351,5734.0643,39000 -4505.3362,3154.6704,39000",
            "Ellipse Deformable=Yes 0,0,40000 2384.6367,3816.2164,40000 -2968.1683,1854.7174,40000"})
        player.play(commandFileLines(line), "test");
    std::vector<ObjectId> ids;
    for (const auto& o : s.doc.objects()) ids.push_back(o.id);
    CHECK(ids.size() == 6);
    std::vector<const ON_Curve*> cs;
    for (ObjectId id : ids) cs.push_back(ON_Curve::Cast(s.doc.find(id)->geometry.get()));
    const auto t0 = std::chrono::steady_clock::now();
    const LoftResult r = loftCurves(cs, LoftStyle::Normal, false, s.doc.absoluteTolerance());
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (!r.brep || secs >= 5) std::printf("  loft %.2f s, %s\n", secs, r.brep ? "made" : r.error.c_str());
    CHECK(r.brep && secs < testing::loadScaled(5));
    CHECK(r.brep && r.brep->m_F.Count() == 1 && creasesOf(r.brep->m_F[0], false, ON_PI / 180.0, nullptr).empty());
}
