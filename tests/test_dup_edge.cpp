// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DupEdge, DupBorder, DupFaceBorder and picking surface edges and faces (docs/commands/dup_edge.md).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/DupEdge.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Top view at 10 px per unit, origin at (100,100), screen y pointing down; the viewer is above (+z).
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
const auto fromAbove = [](const ON_3dPoint& p) { return -p.z; };

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId box()
    {
        type({"Box", "0,0", "10,10", "5"});
        return doc.objects().back().id;
    }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    std::vector<const ON_Curve*> curves() const
    {
        std::vector<const ON_Curve*> v;
        for (const auto& o : doc.objects())
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    // An edge of the brep whose ends are a and b (either way); -1 if none.
    int edgeBetween(dn::ObjectId id, const ON_3dPoint& a, const ON_3dPoint& b) const
    {
        const ON_Brep* br = brep(id);
        for (int i = 0; i < br->m_E.Count(); ++i) {
            const ON_3dPoint s = br->m_E[i].PointAtStart(), e = br->m_E[i].PointAtEnd();
            if ((s.DistanceTo(a) < 1e-9 && e.DistanceTo(b) < 1e-9) || (s.DistanceTo(b) < 1e-9 && e.DistanceTo(a) < 1e-9)) return i;
        }
        return -1;
    }
};
double length(const ON_Curve& c) { return dn::arcLength(c, c.Domain().Min(), c.Domain().Max()); }
}  // namespace

TEST(dupedge_pick_edges_and_faces)
{
    Session s;
    const auto b = s.box();
    // From above, the top edge from (0,0,5) to (10,0,5) lies over the bottom one: the top one is picked.
    const dn::SubRef e = dn::pickEdge(s.doc, top, top(P(5, 0)) + ON_2dVector(0, 2), 6, fromAbove);
    CHECK(e.id == b && std::abs(e.at.z - 5) < 1e-9);
    CHECK(!dn::pickEdge(s.doc, top, top(P(5, 5)), 6, fromAbove));  // nothing near an edge
    // The face under the middle of the top: the top face (its normal up, at z 5).
    const dn::SubRef f = dn::pickBrepFace(s.doc, top, fromAbove, top(P(5, 5)), 6);
    CHECK(f.id == b && std::abs(f.at.z - 5) < 1e-6);
}

TEST(dupedge_1_two_top_edges)
{
    Session s;
    const auto b = s.box();
    s.type({"DupEdge"});
    CHECK(s.run.prompt().pickEdges);
    const int e1 = s.edgeBetween(b, P(0, 0, 5), P(10, 0, 5)), e2 = s.edgeBetween(b, P(10, 0, 5), P(10, 10, 5));
    s.run.input(dn::Input::pickedEdge(b, e1, P(5, 0, 5)));
    s.run.input(dn::Input::pickedEdge(b, e2, P(10, 5, 5)));
    s.type({""});
    const auto cs = s.curves();
    CHECK(!s.run.active() && cs.size() == 2 && s.doc.selected().size() == 2);
    bool ok = cs.size() == 2;
    for (const auto* c : cs) ok = ok && std::abs(length(*c) - 10) < 1e-9 && std::abs(c->PointAtStart().z - 5) < 1e-9;
    CHECK(ok);
}

TEST(dupedge_2_click_again_drops_it)
{
    Session s;
    const auto b = s.box();
    const int e1 = s.edgeBetween(b, P(0, 0, 5), P(10, 0, 5));
    s.type({"DupEdge"});
    s.run.input(dn::Input::pickedEdge(b, e1, P(5, 0, 5)));
    s.run.input(dn::Input::pickedEdge(b, e1, P(5, 0, 5)));
    s.type({""});
    CHECK(s.curves().empty() && !s.run.active());
}

TEST(dupedge_3_cylinder_circle)
{
    Session s;
    s.type({"Cylinder", "0,0", "5,0", "0,0,10"});
    const auto cyl = s.doc.objects().back().id;
    const ON_Brep* b = s.brep(cyl);
    int circle = -1;
    for (int i = 0; b && i < b->m_E.Count(); ++i)
        if (b->m_E[i].IsClosed() && std::abs(b->m_E[i].PointAtStart().z - 10) < 1e-9) circle = i;
    CHECK(circle >= 0);
    s.type({"DupEdge"});
    s.run.input(dn::Input::pickedEdge(cyl, circle, P(5, 0, 10)));
    s.type({""});
    const auto cs = s.curves();
    CHECK(cs.size() == 1 && cs[0]->IsClosed() && std::abs(length(*cs[0]) - 2 * ON_PI * 5) < 1e-6);
}

TEST(dupedge_4_border_of_a_plane)
{
    ON_PlaneSurface* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 10), true);
    ps->SetExtents(1, ON_Interval(0, 10), true);
    ON_Brep b;
    ON_Surface* srf = ps;
    b.Create(srf);
    const auto loops = dn::borderCurves(b, 0.001);
    CHECK(loops.size() == 1 && loops[0]->IsClosed() && std::abs(length(*loops[0]) - 40) < 1e-9);
}

TEST(dupedge_5_6_open_and_closed_box)
{
    Session s;
    const auto id = s.box();
    ON_Brep open(*s.brep(id));
    for (int fi = 0; fi < open.m_F.Count(); ++fi) {
        const ON_BrepFace& f = open.m_F[fi];
        const ON_3dPoint mid = f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid());
        if (std::abs(mid.z - 5) < 1e-9) {
            open.DeleteFace(open.m_F[fi], true);
            break;
        }
    }
    open.Compact();
    const auto loops = dn::borderCurves(open, 0.001);
    CHECK(loops.size() == 1 && loops[0]->IsClosed() && std::abs(length(*loops[0]) - 40) < 1e-9);
    // The closed box: no border.
    s.doc.setSelection({id});
    s.type({"DupBorder"});
    CHECK(s.curves().empty() && s.said.find("No naked edges") != std::string::npos);
}

TEST(dupedge_7_border_with_a_hole)
{
    Session s;
    ON_Polyline outer;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)}) outer.Append(p);
    s.doc.setSelection({s.doc.add(ON_PolylineCurve(outer)), s.doc.add(ON_ArcCurve(ON_Circle(P(5, 5), 2)))});
    s.type({"PlanarSrf"});
    dn::ObjectId srf = 0;
    for (const auto& o : s.doc.objects())
        if (ON_Brep::Cast(o.geometry.get())) srf = o.id;
    const auto before = s.curves().size();
    s.doc.setSelection({srf});
    s.type({"DupBorder"});
    CHECK(s.curves().size() == before + 2);
}

TEST(dupedge_8_face_border)
{
    Session s;
    const auto b = s.box();
    s.type({"DupFaceBorder"});
    CHECK(s.run.prompt().pickFaces);
    const dn::SubRef f = dn::pickBrepFace(s.doc, top, fromAbove, top(P(5, 5)), 6);
    s.run.input(dn::Input::pickedFace(f.id, f.index, f.at));
    s.type({""});
    const auto cs = s.curves();
    CHECK(f.id == b && cs.size() == 1 && cs[0]->IsClosed() && std::abs(length(*cs[0]) - 40) < 1e-9);
    if (!cs.empty()) CHECK(std::abs(cs[0]->PointAtStart().z - 5) < 1e-9);
}

TEST(dupedge_9_edges_into_edge_srf)
{
    Session s;
    const auto b = s.box();
    s.type({"DupEdge"});
    for (const auto& [a, c] : {std::pair{P(0, 0, 5), P(10, 0, 5)}, std::pair{P(10, 0, 5), P(10, 10, 5)},
                               std::pair{P(10, 10, 5), P(0, 10, 5)}, std::pair{P(0, 10, 5), P(0, 0, 5)}})
        s.run.input(dn::Input::pickedEdge(b, s.edgeBetween(b, a, c), a));
    s.type({"", "EdgeSrf"});  // the four new curves are selected
    int breps = 0;
    for (const auto& o : s.doc.objects()) breps += ON_Brep::Cast(o.geometry.get()) != nullptr;
    CHECK(breps == 2);
}

TEST(dupedge_10_undo_and_file)
{
    Session s;
    const auto b = s.box();
    s.type({"DupEdge"});
    s.run.input(dn::Input::pickedEdge(b, s.edgeBetween(b, P(0, 0, 5), P(10, 0, 5)), P(5, 0, 5)));
    s.type({""});
    CHECK(s.curves().size() == 1);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_dupedge.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2);
    std::filesystem::remove(path);
    s.type({"Undo"});
    CHECK(s.curves().empty());
}
