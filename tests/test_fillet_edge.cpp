// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FilletEdge, step one (docs/commands/fillet_edge.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    // The edge of `id` whose middle is at `mid`.
    int edge(dn::ObjectId id, const ON_3dPoint& mid) const
    {
        const ON_Brep* b = brep(id);
        int best = -1;
        double bd = 1e300;
        for (int i = 0; i < b->m_E.Count(); ++i) {
            const double d = b->m_E[i].PointAt(b->m_E[i].Domain().Mid()).DistanceTo(mid);
            if (d < bd) bd = d, best = i;
        }
        return bd < 1e-6 ? best : -1;
    }
    // FilletEdge on these edges (by their middles) with radius r; Enter twice (preview, then make).
    void fillet(dn::ObjectId id, std::initializer_list<ON_3dPoint> mids, const char* r)
    {
        std::vector<int> es;
        for (const auto& m : mids) es.push_back(edge(id, m));
        type({"FilletEdge", "Radius", r});
        for (int e : es) run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
        type({""});
        if (run.active() && run.prompt().text.rfind("Press Enter to fillet", 0) == 0) type({""});
    }
};

// Volume from a fine mesh (the display mesh's facets are too coarse for curved faces here).
double volume(const ON_Brep& b)
{
    dn::MeshSettings fine;
    fine.maxDeviation = 1e-5;
    fine.maxAngle = 1;
    fine.maxPerSpan = 2048;
    const dn::DisplayMesh m = dn::meshBrep(b, fine);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_DotProduct(ON_3dVector(m.vertices[size_t(i)]), ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)]))) / 6;
    };
    for (const auto& q : m.faces) {
        tri(q[0], q[1], q[2]);
        if (q[2] != q[3]) tri(q[0], q[2], q[3]);
    }
    return v;
}
}  // namespace

TEST(filletedge_1_one_box_edge)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.fillet(id, {P(10, 10, 5)}, "2");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 7);
    CHECK(b && near(volume(*b), 1000 - (4 - ON_PI) * 10, 5e-4));
    // The rounded face: a quarter cylinder of radius 2 round x = y = 8.
    double worst = 0;
    if (b)
        for (int f = 0; f < b->m_F.Count(); ++f) {
            ON_Plane pl;
            if (b->m_F[f].IsPlanar(&pl, 1e-6)) continue;
            std::unique_ptr<ON_Brep> one(b->DuplicateFace(f, false));
            for (const auto& v : dn::meshBrep(*one).vertices) worst = std::max(worst, std::abs(std::hypot(v.x - 8, v.y - 8) - 2));
        }
    CHECK(worst < 1e-3);
}

TEST(filletedge_2_four_vertical_edges)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.fillet(id, {P(0, 0, 5), P(10, 0, 5), P(10, 10, 5), P(0, 10, 5)}, "2");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid() && b->m_F.Count() == 10);
    CHECK(b && near(volume(*b), 1000 - 4 * (4 - ON_PI) * 10, 5e-4));
}

TEST(filletedge_3_inner_corner_adds)
{
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    s.doc.setSelection({s.doc.add(ON_PolylineCurve(pts))});
    s.type({"ExtrudeCrv", "Solid", "5"});
    const auto id = s.last();
    CHECK(s.brep(id) && s.brep(id)->IsSolid() && near(volume(*s.brep(id)), 320, 1e-9));
    s.fillet(id, {P(4, 4, 2.5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && near(volume(*b), 320 + (1 - ON_PI / 4) * 5, 5e-4));
}

TEST(filletedge_4_cylinder_rim)
{
    Session s;
    s.type({"Cylinder", "0,0,0", "5", "10"});
    const auto id = s.last();
    CHECK(s.brep(id) && s.brep(id)->IsSolid());
    s.fillet(id, {P(-5, 0, 10)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    // Pappus: the ring removed has cross-section 1 - pi/4 with its centroid at radius 4 + (1/6)/(1 - pi/4).
    const double a = 1 - ON_PI / 4, rho = 4 + (1.0 / 6) / a;
    CHECK(b && near(volume(*b), 250 * ON_PI - 2 * ON_PI * rho * a, 5e-4));
}

TEST(filletedge_5_where_two_boxes_meet)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto a = s.last();
    s.type({"Box", "8,2", "15,8", "5"});
    const auto b2 = s.last();
    s.doc.setSelection({a, b2});
    s.type({"BooleanUnion"});
    const auto id = s.doc.selected().empty() ? s.last() : s.doc.selected()[0];
    CHECK(s.brep(id) && s.brep(id)->IsSolid() && near(volume(*s.brep(id)), 1150, 1e-6));
    s.fillet(id, {P(10, 5, 5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && near(volume(*b), 1150 + (1 - ON_PI / 4) * 6, 5e-4));
}

TEST(filletedge_6_radius_too_large)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    const auto before = s.brep(id)->m_F.Count();
    s.fillet(id, {P(10, 10, 5)}, "12");
    CHECK(s.said.find("could not be") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(s.brep(id)->m_F.Count() == before && s.brep(id)->IsSolid());
}

TEST(filletedge_7_corner_refused)
{
    // Corners are done since docs/commands/fillet_corners.md; an outer and an inner edge meeting is not.
    Session s;
    ON_3dPointArray pts;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pts.Append(p);
    s.doc.setSelection({s.doc.add(ON_PolylineCurve(pts))});
    s.type({"ExtrudeCrv", "Solid", "5"});
    const auto id = s.last();
    const int before = s.brep(id)->m_F.Count();
    s.fillet(id, {P(4, 4, 2.5), P(4, 7, 5)}, "1");  // the inner upright edge and a top edge, at (4, 4, 5)
    CHECK(s.said.find("Outer and inner edges meet at a corner") != std::string::npos);
    // Still shown, in red (batch 16, docs/commands/fillet_drag.md: the chosen edges are called out, those not done in red).
    size_t red = 0;
    for (const auto& m : s.run.preview(P(0, 0)).marks) red += m.color.Red() > 200 && m.color.Green() < 60 ? m.curves.size() : 0;
    CHECK(s.run.active() && red == 2);
    s.run.input(dn::Input::escape());
    CHECK(s.brep(id)->m_F.Count() == before);
}

TEST(filletedge_8_options)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    const int e = s.edge(id, P(10, 10, 5));
    s.type({"FilletEdge", "Radius", "1.5"});
    CHECK(s.run.prompt().options[0].value == "1.5");
    s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
    s.run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));  // again: dropped
    CHECK(s.run.preview(P(0, 0)).curves.empty());
    s.run.input(dn::Input::escape());
    s.type({"FilletEdge"});
    CHECK(s.run.prompt().options[0].value == "1.5");  // remembered
    s.run.input(dn::Input::escape());
}

TEST(filletedge_9_undo_and_file)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.fillet(id, {P(10, 10, 5), P(0, 0, 5)}, "2");
    CHECK(s.brep(id)->m_F.Count() == 8);
    s.type({"Undo"});
    CHECK(s.brep(id)->m_F.Count() == 6);
    s.type({"Redo"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_filletedge.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int ok = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) ok += x->IsValid() && x->IsSolid() && near(volume(*x), 1000 - 2 * (4 - ON_PI) * 10, 5e-4);
    CHECK(ok == 1);
    std::filesystem::remove(path);
}

TEST(filletedge_10_light_surfaces)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto id = s.last();
    s.fillet(id, {P(10, 10, 5)}, "2");
    int worst = 0;
    for (int f = 0; f < s.brep(id)->m_F.Count(); ++f) {
        ON_NurbsSurface ns;
        s.brep(id)->m_F[f].SurfaceOf()->GetNurbForm(ns);
        worst = std::max({worst, ns.CVCount(0), ns.CVCount(1)});
    }
    CHECK(worst <= 12);
}

TEST(filletedge_open_polysurface_and_unjoined)
{
    // Found in use (2026-11-08): two surfaces meeting at an edge. Not joined: a clear message; joined
    // (an open polysurface, nothing at the edge's ends): the fillet stops at the faces' edges.
    Session s;
    ON_3dPointArray top, side;
    for (const auto& p : {P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10), P(0, 0, 10)}) top.Append(p);
    for (const auto& p : {P(10, 0, 0), P(10, 10, 0), P(10, 10, 10), P(10, 0, 10), P(10, 0, 0)}) side.Append(p);
    const ON_PolylineCurve ct(top), cs(side);
    const auto a = s.doc.add(*dn::planarSurfaces({&ct}, ON_3dVector::ZAxis, 0.001).breps[0]);
    const auto b = s.doc.add(*dn::planarSurfaces({&cs}, ON_3dVector::XAxis, 0.001).breps[0]);
    s.fillet(a, {P(10, 5, 10)}, "2");
    CHECK(s.said.find("not joined") != std::string::npos && s.said.find("..") == std::string::npos);
    s.run.input(dn::Input::escape());
    s.doc.setSelection({a, b});
    s.type({"Join"});
    const auto j = s.last();
    CHECK(s.brep(j) && s.brep(j)->m_F.Count() == 2);
    s.fillet(j, {P(10, 5, 10)}, "2");
    const ON_Brep* r = s.brep(j);
    CHECK(r && r->IsValid() && r->m_F.Count() == 3);
    // The rounded face: radius 2 round x = 8, z = 8, from y = 0 to 10.
    double worst = 0;
    ON_BoundingBox bb;
    if (r)
        for (int f = 0; f < r->m_F.Count(); ++f) {
            ON_Plane pl;
            if (r->m_F[f].IsPlanar(&pl, 1e-6)) continue;
            std::unique_ptr<ON_Brep> one(r->DuplicateFace(f, false));
            for (const auto& v : dn::meshBrep(*one).vertices) {
                worst = std::max(worst, std::abs(std::hypot(v.x - 8, v.z - 8) - 2));
                bb.Set(v, bb.IsValid());
            }
        }
    CHECK(worst < 1e-3 && std::abs(bb.m_min.y) < 1e-3 && std::abs(bb.m_max.y - 10) < 1e-3);
}
