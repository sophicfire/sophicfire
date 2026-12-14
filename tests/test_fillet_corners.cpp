// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FilletEdge and ChamferEdge at corners (docs/commands/fillet_corners.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
const double A = 1 - ON_PI / 4;  // a unit fillet's cross-section
const double K = 1 - ON_PI / 6;  // a unit cube's corner outside an eighth of the ball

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
    // FilletEdge or ChamferEdge on these edges; Enter twice (preview, then make).
    void round(const char* cmd, dn::ObjectId id, const std::vector<int>& es, const char* size)
    {
        const bool chamfer = std::string(cmd) == "ChamferEdge";
        type({cmd, chamfer ? "Distance" : "Radius", size});
        for (int e : es) run.input(dn::Input::pickedEdge(id, e, ON_3dPoint::UnsetPoint));
        type({""});
        if (run.active() && run.prompt().text.rfind("Press Enter to", 0) == 0) type({""});
        if (run.active()) run.input(dn::Input::escape());
    }
    void round(const char* cmd, dn::ObjectId id, std::initializer_list<ON_3dPoint> mids, const char* size)
    {
        std::vector<int> es;
        for (const auto& m : mids) es.push_back(edge(id, m));
        round(cmd, id, es, size);
    }
    dn::ObjectId box()
    {
        type({"Box", "0,0", "10,10", "10"});
        return last();
    }
};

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

bool solid(const ON_Brep* b) { return b && b->IsValid() && b->IsSolid(); }

// The faces of `b` lying on the ball round `c` of radius `r` (all their mesh points on it).
int facesOnBall(const ON_Brep& b, const ON_3dPoint& c, double r)
{
    int count = 0;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        std::unique_ptr<ON_Brep> one(b.DuplicateFace(i, false));
        double worst = 0;
        for (const auto& v : dn::meshBrep(*one).vertices) worst = std::max(worst, std::abs(v.DistanceTo(c) - r));
        count += worst < 1e-3;
    }
    return count;
}

const std::initializer_list<ON_3dPoint> kTop = {P(5, 0, 10), P(10, 5, 10), P(5, 10, 10), P(0, 5, 10)};
}  // namespace

TEST(corners_1_two_top_edges)
{
    Session s;
    const auto id = s.box();
    s.round("FilletEdge", id, {P(5, 10, 10), P(10, 5, 10)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 8);
    // Two fillets 10 long, less where they overlap in the corner: (5/3 - pi/2).
    CHECK(b && near(volume(*b), 1000 - 20 * A + (5.0 / 3 - ON_PI / 2), 5e-4));
}

TEST(corners_2_three_edges_at_a_corner)
{
    Session s;
    const auto id = s.box();
    s.round("FilletEdge", id, {P(5, 10, 10), P(10, 5, 10), P(10, 10, 5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 10);
    CHECK(b && near(volume(*b), 1000 - 27 * A - K, 5e-4));
    CHECK(b && facesOnBall(*b, P(9, 9, 9), 1) == 1);
}

TEST(corners_3_top_ring)
{
    Session s;
    const auto id = s.box();
    s.round("FilletEdge", id, kTop, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 10);
    CHECK(b && near(volume(*b), 1000 - 40 * A + 4 * (5.0 / 3 - ON_PI / 2), 5e-4));
}

TEST(corners_4_all_twelve_edges)
{
    Session s;
    const auto id = s.box();
    std::vector<int> all;
    for (int i = 0; i < s.brep(id)->m_E.Count(); ++i) all.push_back(i);
    s.round("FilletEdge", id, all, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 26);
    CHECK(b && near(volume(*b), 1000 - 12 * 8 * A - 8 * K, 5e-4));
    CHECK(b && facesOnBall(*b, P(1, 1, 1), 1) == 1 && facesOnBall(*b, P(9, 9, 9), 1) == 1);
}

TEST(corners_5_chamfer_three_edges)
{
    Session s;
    const auto id = s.box();
    s.round("ChamferEdge", id, {P(5, 10, 10), P(10, 5, 10), P(10, 10, 5)}, "1");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 10);
    // Three strips 9 long, half a unit square across, and the corner beyond x + y + z = 28.
    CHECK(b && near(volume(*b), 1000 - 13.5 - 5.0 / 6, 1e-6));
    // And all twelve: a cut cube.
    Session t;
    const auto id2 = t.box();
    std::vector<int> all;
    for (int i = 0; i < t.brep(id2)->m_E.Count(); ++i) all.push_back(i);
    t.round("ChamferEdge", id2, all, "1");
    const ON_Brep* c = t.brep(id2);
    CHECK(solid(c) && c->m_F.Count() == 26);
    CHECK(c && near(volume(*c), 1000 - 12 * 8 * 0.5 - 8 * 5.0 / 6, 1e-6));
}

TEST(corners_6_rounded_rectangle_ring)
{
    Session s;
    ON_PolyCurve pc;
    auto arc = [&](double cx, double cy, double a0) {
        ON_Arc a(ON_Circle(ON_Plane(P(cx, cy), ON_3dVector::ZAxis), 2), ON_Interval(a0, a0 + ON_PI / 2));
        pc.Append(new ON_ArcCurve(a));
    };
    pc.Append(new ON_LineCurve(P(2, 0), P(8, 0)));
    arc(8, 2, -ON_PI / 2);
    pc.Append(new ON_LineCurve(P(10, 2), P(10, 4)));
    arc(8, 4, 0);
    pc.Append(new ON_LineCurve(P(8, 6), P(2, 6)));
    arc(2, 4, ON_PI / 2);
    pc.Append(new ON_LineCurve(P(0, 4), P(0, 2)));
    arc(2, 2, ON_PI);
    s.doc.setSelection({s.doc.add(pc)});
    s.type({"ExtrudeCrv", "Solid", "5"});
    const auto id = s.last();
    const double area = 60 - (4 - ON_PI) * 4;
    CHECK(solid(s.brep(id)) && near(volume(*s.brep(id)), 5 * area, 5e-5));
    // The top ring: every edge at z = 5.
    std::vector<int> ring;
    const ON_Brep* b0 = s.brep(id);
    for (int i = 0; i < b0->m_E.Count(); ++i)
        if (std::abs(b0->m_E[i].PointAtStart().z - 5) < 1e-9 && std::abs(b0->m_E[i].PointAtEnd().z - 5) < 1e-9 &&
            std::abs(b0->m_E[i].PointAt(b0->m_E[i].Domain().Mid()).z - 5) < 1e-9)
            ring.push_back(i);
    CHECK(ring.size() == 8);
    s.round("FilletEdge", id, ring, "0.5");
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b));
    // Straight runs 16 long; round the corners (Pappus) at radius 2 less the section's centroid inset.
    const double a = 0.25 * A, inset = 0.5 * (1 - (1.0 / 6) / A);
    CHECK(b && near(volume(*b), 5 * area - 16 * a - 2 * ON_PI * (2 - inset) * a, 5e-4));
}

TEST(corners_7_refused)
{
    {
        // An outer and an inner edge meeting.
        Session s;
        ON_3dPointArray pts;
        for (const auto& p : {P(0, 0), P(10, 0), P(10, 4), P(4, 4), P(4, 10), P(0, 10), P(0, 0)}) pts.Append(p);
        s.doc.setSelection({s.doc.add(ON_PolylineCurve(pts))});
        s.type({"ExtrudeCrv", "Solid", "5"});
        const auto id = s.last();
        const int before = s.brep(id)->m_F.Count();
        s.round("FilletEdge", id, {P(4, 4, 2.5), P(4, 7, 5)}, "1");
        CHECK(s.said.find("Outer and inner edges meet at a corner") != std::string::npos && s.brep(id)->m_F.Count() == before);
    }
    {
        // Too large for the corner.
        Session s;
        const auto id = s.box();
        s.round("FilletEdge", id, {P(5, 10, 10), P(10, 5, 10), P(10, 10, 5)}, "6");
        CHECK(s.said.find("could not be") != std::string::npos && s.brep(id)->m_F.Count() == 6);
    }
}

TEST(corners_8_undo_and_file)
{
    Session s;
    const auto id = s.box();
    s.round("FilletEdge", id, {P(5, 10, 10), P(10, 5, 10), P(10, 10, 5)}, "1");
    s.type({"Undo"});
    CHECK(s.brep(id)->m_F.Count() == 6);
    s.type({"Redo"});
    CHECK(s.brep(id)->m_F.Count() == 10);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_corners.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int ok = 0;
    for (const auto& o : back.objects())
        if (const auto* x = ON_Brep::Cast(o.geometry.get())) ok += solid(x) && near(volume(*x), 1000 - 27 * A - K, 5e-4);
    CHECK(ok == 1);
    std::filesystem::remove(path);
}

TEST(corners_9_light)
{
    Session s;
    const auto id = s.box();
    std::vector<int> all;
    for (int i = 0; i < s.brep(id)->m_E.Count(); ++i) all.push_back(i);
    s.round("FilletEdge", id, all, "1");
    const ON_Brep* b = s.brep(id);
    int worst = 0;
    for (int i = 0; b && i < b->m_F.Count(); ++i) {
        ON_NurbsSurface ns;
        b->m_F[i].SurfaceOf()->GetNurbForm(ns);
        worst = std::max({worst, ns.CVCount(0), ns.CVCount(1)});
    }
    CHECK(b && worst <= 12);
}

TEST(corners_box_selects_edges)
{
    // Found in use: edges could only be clicked one by one. A box over them takes them in.
    Session s;
    const auto id = s.box();
    // The top view: x to the right, y up, 10 pixels a unit.
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(10 * p.x, -10 * p.y); };
    auto px = [](double x, double y) { return ON_2dPoint(10 * x, -10 * y); };
    // A window round the whole box: all 12 edges. A window over the right side only: the 4 edges at x = 10
    // (two along y, two upright, seen end on).
    CHECK(dn::edgesInRect(s.doc, top, px(-1, -1), px(11, 11), false).size() == 12);
    CHECK(dn::edgesInRect(s.doc, top, px(9, -1), px(11, 11), false).size() == 4);
    // Crossing the same half also touches the 4 edges running along x.
    CHECK(dn::edgesInRect(s.doc, top, px(9, -1), px(11, 11), true).size() == 8);
    // The command adds the box's edges (a second box over some of them does not drop them).
    std::vector<std::pair<std::uint64_t, int>> parts;
    for (const auto& e : dn::edgesInRect(s.doc, top, px(-1, -1), px(11, 11), false)) parts.emplace_back(e.id, e.index);
    s.type({"FilletEdge", "Radius", "1"});
    s.run.input(dn::Input::pickedEdges(parts));
    s.run.input(dn::Input::pickedEdges(parts));
    size_t shown = 0;  // the chosen edges called out (docs/commands/fillet_drag.md)
    for (const auto& m : s.run.preview(P(0, 0)).marks) shown += m.curves.size();
    CHECK(shown == 12);
    s.type({""});
    const ON_Brep* b = s.brep(id);
    CHECK(solid(b) && b->m_F.Count() == 26);
    // DupEdge too.
    s.type({"DupEdge"});
    parts.clear();
    for (const auto& e : dn::edgesInRect(s.doc, top, px(-1, -1), px(11, 11), false)) parts.emplace_back(e.id, e.index);
    s.run.input(dn::Input::pickedEdges(parts));
    const size_t before = s.doc.objects().size();
    s.type({""});
    CHECK(s.doc.objects().size() > before);
}
