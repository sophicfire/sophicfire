// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// PlanarSrf (docs/commands/planar_srf.md, section 7).
#include <cmath>
#include <cstdio>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "core/Picking.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_PolylineCurve rect(double x0, double y0, double x1, double y1, double z = 0)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z), P(x1, y0, z), P(x1, y1, z), P(x0, y1, z), P(x0, y0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
ON_ArcCurve circle(double x, double y, double r) { return ON_ArcCurve(ON_Circle(P(x, y), r)); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string last;
    std::vector<dn::ObjectId> curves;
    void add(const ON_Curve& c) { curves.push_back(doc.add(c)); }
    void planarSrf()
    {
        doc.setSelection(curves);
        run.typed("PlanarSrf");
    }
    std::vector<const ON_Brep*> breps() const
    {
        std::vector<const ON_Brep*> out;
        for (const auto& o : doc.objects())
            if (const auto* b = ON_Brep::Cast(o.geometry.get())) out.push_back(b);
        return out;
    }
};

double meshArea(const ON_Brep& b) { return dn::meshBrep(b).area(); }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }

ON_3dVector frontNormal(const ON_Brep& b)
{
    const ON_BrepFace& f = b.m_F[0];
    ON_3dVector n = f.NormalAt(f.Domain(0).Mid(), f.Domain(1).Mid());
    return f.m_bRev ? -n : n;
}
}  // namespace

TEST(planar_1_rectangle)
{
    Session s;
    s.add(rect(0, 0, 20, 10));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->m_F.Count() == 1 && b[0]->m_E.Count() == 4 && b[0]->m_L.Count() == 1);
    CHECK(b.size() == 1 && near(meshArea(*b[0]), 200, 1e-9));
    CHECK(s.doc.find(s.curves[0]) != nullptr);  // the curve is kept
    CHECK(s.doc.selected().empty());
}

TEST(planar_2_circle_exact_edge)
{
    Session s;
    s.add(circle(3, 4, 5));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid());
    if (b.size() != 1) return;
    bool exact = true;
    for (int ei = 0; ei < b[0]->m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b[0]->m_E[ei];
        for (int i = 0; i <= 50; ++i)
            exact = exact && std::abs(e.PointAt(e.Domain().ParameterAt(i / 50.0)).DistanceTo(P(3, 4)) - 5) < 1e-9;
    }
    CHECK(exact);
    CHECK(near(meshArea(*b[0]), 25 * ON_PI, 0.005));
}

TEST(planar_3_freeform)
{
    Session s;
    auto c = dn::curveFromControlPoints({P(0, 0), P(10, -3), P(14, 6), P(6, 12), P(-3, 7)}, 3, true);
    s.add(*c);
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid());
    if (b.size() != 1) return;
    bool on = true;
    for (int ei = 0; ei < b[0]->m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b[0]->m_E[ei];
        for (int i = 0; i <= 40; ++i) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(i / 40.0));
            on = on && p.DistanceTo(c->PointAt(dn::closestParameter(*c, p))) < 1e-9;
        }
    }
    CHECK(on);
}

TEST(planar_4_hole)
{
    Session s;
    s.add(rect(0, 0, 20, 10));
    s.add(circle(10, 5, 3));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->m_L.Count() == 2);
    if (b.size() != 1) return;
    CHECK(b[0]->m_L[0].m_type == ON_BrepLoop::outer && b[0]->m_L[1].m_type == ON_BrepLoop::inner);
    CHECK(near(meshArea(*b[0]), 200 - 9 * ON_PI, 0.005));
}

TEST(planar_5_island)
{
    Session s;
    s.add(rect(0, 0, 40, 40));
    s.add(circle(20, 20, 15));
    s.add(rect(15, 15, 25, 25));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 2);
    if (b.size() != 2) return;
    const ON_Brep* big = b[0]->m_L.Count() == 2 ? b[0] : b[1];
    const ON_Brep* small = big == b[0] ? b[1] : b[0];
    CHECK(big->m_L.Count() == 2 && small->m_L.Count() == 1);
    CHECK(near(meshArea(*big), 1600 - 225 * ON_PI, 0.005) && near(meshArea(*small), 100, 1e-9));
}

TEST(planar_6_separate)
{
    Session s;
    s.add(circle(0, 0, 3));
    s.add(circle(10, 0, 3));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 2 && b[0]->m_L.Count() == 1 && b[1]->m_L.Count() == 1);
}

TEST(planar_7_different_planes)
{
    Session s;
    s.add(circle(0, 0, 3));
    s.add(ON_ArcCurve(ON_Circle(ON_Plane(P(20, 0, 5), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), 3)));  // in a Front-like plane
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 2);
    if (b.size() != 2) return;
    int top = 0, front = 0;
    for (const ON_Brep* x : b) {
        const ON_3dVector n = frontNormal(*x);
        if (std::abs(n.z) > 0.999) ++top;
        if (std::abs(n.y) > 0.999) ++front;
    }
    CHECK(top == 1 && front == 1);
}

TEST(planar_8_bad_curves)
{
    Session s;
    s.add(ON_LineCurve(P(0, 0), P(5, 0)));  // open
    ON_Polyline bent;
    for (const auto& p : {P(0, 10), P(5, 10, 3), P(5, 15), P(0, 15), P(0, 10)}) bent.Append(p);
    s.add(ON_PolylineCurve(bent));  // closed, not planar
    s.planarSrf();
    CHECK(s.breps().empty());
    const auto r = dn::planarSurfaces({ON_Curve::Cast(s.doc.find(s.curves[0])->geometry.get()),
                                       ON_Curve::Cast(s.doc.find(s.curves[1])->geometry.get())},
                                      ON_3dVector(0, 0, 1), s.doc.absoluteTolerance());
    CHECK(r.breps.empty() && r.open == 1 && r.nonPlanar == 1);
    // A good curve among bad ones is still made.
    Session t;
    t.add(ON_LineCurve(P(0, 0), P(5, 0)));
    t.add(circle(20, 20, 2));
    t.planarSrf();
    CHECK(t.breps().size() == 1);
}

TEST(planar_8b_crossing_curves_each_get_a_face)
{
    // Closed curves crossing each other: each its own face (they overlap), none a hole.
    Session s;
    s.add(rect(0, 0, 10, 10));
    s.add(rect(5, 5, 15, 15));
    s.add(circle(10, 10, 3));  // crosses both
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 3);
    bool noHoles = true;
    for (const ON_Brep* x : b) noHoles = noHoles && x->IsValid() && x->m_L.Count() == 1;
    CHECK(noHoles);
    // N-G2: of two crossing curves only the smaller stands alone; the larger keeps the curve inside it as a hole.
    Session t;
    t.add(rect(0, 0, 20, 20));
    t.add(rect(15, 15, 30, 30));
    t.add(circle(5, 5, 2));
    t.planarSrf();
    const auto tb = t.breps();
    CHECK(tb.size() == 2);
    int holed = 0;
    for (const ON_Brep* x : tb) holed += x->m_L.Count() == 2 ? 1 : 0;
    CHECK(holed == 1);
}

namespace {
ON_PolylineCurve polyline(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (const auto& p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}
}  // namespace

TEST(planar_8c_self_crossing_bow_tie)
{
    // A bow tie crosses itself once: its outline is two triangles, each a face.
    Session s;
    s.add(polyline({P(20, 0), P(30, 10), P(30, 0), P(20, 10), P(20, 0)}));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 2);
    for (const ON_Brep* x : b) CHECK(x->IsValid() && x->m_L.Count() == 1 && near(meshArea(*x), 25, 1e-6));
}

TEST(planar_8d_self_crossing_outer_outline)
{
    // A square whose path runs inside and makes a small loop: the face is the outer outline only
    // (the small loop is filled, the notch open to the outside is not part of it).
    Session s;
    s.add(polyline({P(0, 0), P(20, 0), P(20, 20), P(0, 20), P(0, 8), P(12, 8), P(12, 14), P(6, 14), P(6, 2), P(0, 2),
                    P(0, 0)}));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->m_L.Count() == 1);
    CHECK(b.size() == 1 && near(meshArea(*b[0]), 400 - 36, 1e-6));
    CHECK(b.size() == 1 && frontNormal(*b[0]).z > 0.999);
}

TEST(planar_8e_self_crossing_freeform)
{
    // A smooth figure eight: two faces meeting where the curve crosses itself; their edges lie on the curve.
    Session s;
    auto c = dn::curveFromControlPoints({P(-10, 5), P(-10, -5), P(10, 5), P(10, -5)}, 3, true);
    s.add(*c);
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 2);
    bool on = true;
    double area = 0;
    for (const ON_Brep* x : b) {
        on = on && x->IsValid();
        area += meshArea(*x);
        for (int ei = 0; ei < x->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = x->m_E[ei];
            for (int i = 0; i <= 20; ++i) {
                const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(i / 20.0));
                on = on && p.DistanceTo(c->PointAt(dn::closestParameter(*c, p))) < 1e-9;
            }
        }
    }
    CHECK(on);
    CHECK(b.size() == 2 && near(meshArea(*b[0]), meshArea(*b[1]), 0.01));  // symmetric halves
}

TEST(planar_8f_open_curve_with_a_loop)
{
    // An open polyline that crosses itself: the loop it closes is a face; the loose ends are not.
    Session s;
    s.add(polyline({P(0, 10), P(10, 0), P(10, -5), P(5, -5), P(5, 15)}));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && b[0]->m_L.Count() == 1);
    CHECK(b.size() == 1 && near(meshArea(*b[0]), 37.5, 1e-6));
    CHECK(b.size() == 1 && frontNormal(*b[0]).z > 0.999);
}

TEST(planar_8g_open_freeform_with_a_loop)
{
    // A smooth open curve shaped like an alpha: one face, its edge on the curve.
    Session s;
    auto c = dn::curveFromControlPoints({P(-12, 8), P(4, -8), P(12, 0), P(4, 8), P(-12, -8)}, 3, false);
    s.add(*c);
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid());
    if (b.size() != 1) return;
    bool on = true;
    for (int ei = 0; ei < b[0]->m_E.Count(); ++ei) {
        const ON_BrepEdge& e = b[0]->m_E[ei];
        for (int i = 0; i <= 20; ++i) {
            const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(i / 20.0));
            on = on && p.DistanceTo(c->PointAt(dn::closestParameter(*c, p))) < 1e-6;
        }
    }
    CHECK(on);
    // An open curve that does not cross itself still makes nothing.
    Session t;
    t.add(*dn::curveFromControlPoints({P(0, 0), P(5, 5), P(10, 0)}, 3, false));
    t.planarSrf();
    CHECK(t.breps().empty());
}

TEST(planar_9_normal_up)
{
    for (bool reversed : {false, true}) {
        Session s;
        ON_ArcCurve c = circle(0, 0, 4);
        if (reversed) c.Reverse();
        s.add(c);
        s.planarSrf();
        const auto b = s.breps();
        CHECK(b.size() == 1 && frontNormal(*b[0]).z > 0.999);
    }
}

TEST(planar_10_mesh_has_hole)
{
    Session s;
    s.add(rect(0, 0, 20, 10));
    s.add(circle(6, 5, 3));
    s.add(rect(12, 2, 17, 8));  // two holes
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->m_L.Count() == 3);
    if (b.size() != 1) return;
    const dn::DisplayMesh m = dn::meshBrep(*b[0]);
    bool ok = !m.faces.empty();
    for (const auto& f : m.faces) {
        const ON_3dPoint c = (m.vertices[f[0]] + m.vertices[f[1]] + m.vertices[f[2]]) / 3;
        ok = ok && c.x > 0 && c.x < 20 && c.y > 0 && c.y < 10;  // inside the outer edge
        ok = ok && c.DistanceTo(P(6, 5)) > 3 - 0.02;                        // not in the round hole
        ok = ok && !(c.x > 12 && c.x < 17 && c.y > 2 && c.y < 8);           // not in the square hole
        ok = ok && m.normals[size_t(f[0])].z > 0.999;
        const ON_3dVector n = ON_CrossProduct(m.vertices[f[1]] - m.vertices[f[0]], m.vertices[f[2]] - m.vertices[f[0]]);
        ok = ok && n.z > 0;  // winding agrees with the normal
    }
    CHECK(ok);
    CHECK(near(m.area(), 200 - 9 * ON_PI - 30, 0.005));
}

TEST(planar_11_escape_and_undo)
{
    Session s;
    s.add(circle(0, 0, 3));
    s.run.typed("PlanarSrf");  // nothing selected: asks for curves
    CHECK(s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.breps().empty());
    s.planarSrf();
    CHECK(s.breps().size() == 1);
    s.run.typed("Undo");
    CHECK(s.breps().empty() && s.doc.find(s.curves[0]));
}

TEST(planar_12_saved_and_reopened)
{
    Session s;
    s.add(rect(0, 0, 20, 10));
    s.add(circle(10, 5, 3));
    s.planarSrf();
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_planar.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Brep* b = nullptr;
    for (const auto& o : back.objects())
        if (const auto* bb = ON_Brep::Cast(o.geometry.get())) b = bb;
    CHECK(b && b->IsValid() && b->m_L.Count() == 2 && near(meshArea(*b), 200 - 9 * ON_PI, 0.005));
    std::filesystem::remove(path);
}

TEST(pick_face_in_shaded_view)
{
    // Two stacked squares seen from above: a click inside picks the upper one; outside picks nothing.
    dn::Document doc;
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const auto distance = [](const ON_3dPoint& p) { return -p.z; };  // looking down: higher is nearer
    const ON_PolylineCurve lowEdge = rect(0, 0, 10, 10, 0), highEdge = rect(5, 0, 15, 10, 4);
    const auto low = dn::planarSurfaces({&lowEdge}, ON_3dVector(0, 0, 1), 0.001);
    const auto high = dn::planarSurfaces({&highEdge}, ON_3dVector(0, 0, 1), 0.001);
    const dn::ObjectId a = doc.add(*low.breps[0]), b = doc.add(*high.breps[0]);
    CHECK(dn::pickFace(doc, top, distance, ON_2dPoint(120, 50)) == a);   // (2, 5): only the low one
    CHECK(dn::pickFace(doc, top, distance, ON_2dPoint(170, 50)) == b);   // (7, 5): both; the high one is nearer
    CHECK(dn::pickFace(doc, top, distance, ON_2dPoint(300, 50)) == 0);   // (20, 5): nothing
}

TEST(planar_lines_meeting_end_to_end)
{
    // Four separate lines whose ends meet (not joined, drawn in any direction) make a surface; a stray
    // line is reported (user report).
    Session s;
    s.add(ON_LineCurve(P(0, 0), P(20, 0)));
    s.add(ON_LineCurve(P(20, 10), P(20, 0)));  // the other way round
    s.add(ON_LineCurve(P(0, 10), P(20, 10)));
    s.add(ON_LineCurve(P(0, 0), P(0, 10)));
    s.add(ON_LineCurve(P(40, 0), P(45, 5)));
    s.planarSrf();
    const auto b = s.breps();
    CHECK(b.size() == 1 && b[0]->IsValid() && near(meshArea(*b[0]), 200, 1e-9));
    CHECK(s.doc.objects().size() == 6);  // the lines stay
}

TEST(pick_shaded_not_through_faces)
{
    // Two flat squares seen from above, the upper one covering part of the lower one's edge: a click
    // on that edge (hidden under the upper face) picks the upper face; a click on the lower edge where
    // nothing covers it picks the lower one.
    dn::Document doc;
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const auto distance = [](const ON_3dPoint& p) { return -p.z; };
    const ON_PolylineCurve lowEdge = rect(0, 0, 10, 10, 0), highEdge = rect(5, -5, 15, 15, 4);
    const auto low = dn::planarSurfaces({&lowEdge}, ON_3dVector(0, 0, 1), 0.001);
    const auto high = dn::planarSurfaces({&highEdge}, ON_3dVector(0, 0, 1), 0.001);
    const dn::ObjectId a = doc.add(*low.breps[0]), b = doc.add(*high.breps[0]);
    CHECK(dn::pickShaded(doc, top, distance, ON_2dPoint(200, 50), 6) == b);  // the low square's right edge, under b
    CHECK(dn::pickShaded(doc, top, distance, ON_2dPoint(100, 50), 6) == a);  // its left edge, uncovered
    CHECK(dn::pickShaded(doc, top, distance, ON_2dPoint(130, 50), 6) == a);  // its face, uncovered
}

TEST(pick_visible_curves_on_surface_edges)
{
    // The user (2026-11-14): four curves made a surface (NetworkSrf), lying on its edges; in Shaded a click there only
    // ever took the surface. Now the curve is with it under the cursor; a curve under another face is not.
    dn::Document doc;
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    const auto distance = [](const ON_3dPoint& p) { return -p.z; };
    const ON_PolylineCurve lowEdge = rect(0, 0, 10, 10, 0), highEdge = rect(5, -5, 15, 15, 4);
    const auto low = dn::planarSurfaces({&lowEdge}, ON_3dVector(0, 0, 1), 0.001);
    const auto high = dn::planarSurfaces({&highEdge}, ON_3dVector(0, 0, 1), 0.001);
    const dn::ObjectId a = doc.add(*low.breps[0]), b = doc.add(*high.breps[0]);
    const dn::ObjectId onEdge = doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 10, 0)));
    const dn::ObjectId covered = doc.add(ON_LineCurve(ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0)));
    const auto left = dn::pickAllVisible(doc, top, distance, ON_2dPoint(100, 50), 6);
    CHECK(std::count(left.begin(), left.end(), onEdge) == 1 && std::count(left.begin(), left.end(), a) == 1);
    const auto right = dn::pickAllVisible(doc, top, distance, ON_2dPoint(200, 50), 6);
    CHECK(std::count(right.begin(), right.end(), covered) == 0);
    (void)b;
}
