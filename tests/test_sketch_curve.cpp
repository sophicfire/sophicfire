// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Sketch, SketchOnSurface, SketchOnPolygonMesh (docs/commands/sketch_curve.md, batch 19), one test per acceptance row.
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/SketchCurve.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    std::vector<const ON_Curve*> curves() const
    {
        std::vector<const ON_Curve*> v;
        for (const auto& o : doc.objects())
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    // One press-drag-release through the points; with `dir`, each comes with a mouse ray along it through the point.
    void stroke(const std::vector<ON_3dPoint>& pts, const ON_3dVector* dir = nullptr)
    {
        for (size_t i = 0; i < pts.size(); ++i) {
            if (dir) run.setCursorRay(ON_Line(pts[i] - 50 * *dir, pts[i] - 49 * *dir), {});
            dn::Input in;
            in.kind = dn::Input::Kind::Drag;
            in.part = i == 0 ? 0 : i + 1 == pts.size() ? 2 : 1;
            in.point = pts[i];
            run.input(in);
        }
    }
};

// A small fixed wobble (a hand's), the same every run.
double wobble(int i) { return 0.02 * std::sin(i * 12.9898) * std::cos(i * 4.1414); }

std::vector<ON_3dPoint> sine(int n, double jitter = 1)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < n; ++i) {
        const double x = 10.0 * i / (n - 1);
        v.push_back(P(x, 2 * std::sin(x) + jitter * wobble(i)));
    }
    return v;
}

std::vector<ON_3dPoint> circle(double r, int n, double upTo, double z = 0)
{
    std::vector<ON_3dPoint> v;
    for (int i = 0; i < n; ++i) {
        const double a = 2 * ON_PI * upTo * i / (n - 1);
        v.push_back(P(r * std::cos(a), r * std::sin(a), z));
    }
    return v;
}

template <class F>
bool everywhere(const ON_Curve& c, int n, F ok)
{
    for (int i = 0; i <= n; ++i)
        if (!ok(c.PointAt(c.Domain().ParameterAt(double(i) / n)))) return false;
    return true;
}

int cvs(const ON_Curve& c)
{
    const auto* n = ON_NurbsCurve::Cast(&c);
    return n ? n->CVCount() : 0;
}

dn::ObjectId addSphere(dn::Document& doc, double r)
{
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, r)));
    return doc.add(*b);
}
}  // namespace

TEST(sketch_1_wobbly_sine_fits_within_tolerance_with_few_points)
{
    Session s;
    s.run.typed("Sketch");
    s.run.typed("FitTolerance=0.1");
    const auto pts = sine(400);
    s.stroke(pts);
    CHECK(s.run.active());  // a pause, not the end
    s.run.typed("");
    const auto c = s.curves();
    CHECK(!s.run.active() && c.size() == 1);
    if (c.size() != 1) return;
    CHECK(c[0]->Degree() == 3);
    CHECK(!c[0]->IsClosed());
    CHECK(dn::sketchDeviation(*c[0], pts) <= 0.1 + 1e-9);
    CHECK(cvs(*c[0]) >= 4 && cvs(*c[0]) < 40);
    CHECK(c[0]->PointAtStart().DistanceTo(pts.front()) < 0.15 && c[0]->PointAtEnd().DistanceTo(pts.back()) < 0.15);
}

TEST(sketch_2_circle_back_at_start_closes_smoothly)
{
    Session s;
    s.run.typed("Sketch");
    const auto pts = circle(5, 200, 0.995);
    s.stroke(pts);
    const auto c = s.curves();
    CHECK(!s.run.active() && c.size() == 1);  // the release back at the start made it
    if (c.size() != 1) return;
    CHECK(c[0]->IsClosed());
    CHECK(c[0]->IsPeriodic());
    CHECK(everywhere(*c[0], 400, [](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 5) < 0.02; }));
    // Smooth across the seam: the same tangent either side.
    const ON_Interval d = c[0]->Domain();
    ON_3dVector a = c[0]->TangentAt(d.Min()), b = c[0]->TangentAt(d.Max());
    CHECK(a * b > 0.9999);
}

TEST(sketch_3_autoclose_no_leaves_it_open)
{
    Session s;
    s.run.typed("Sketch");
    s.run.typed("AutoClose");
    s.stroke(circle(5, 200, 0.995));
    CHECK(s.run.active());
    s.run.typed("");
    const auto c = s.curves();
    CHECK(c.size() == 1 && !c[0]->IsClosed());
}

TEST(sketch_4_press_again_goes_on_with_the_same_curve)
{
    Session s;
    s.run.typed("Sketch");
    s.run.typed("FitTolerance=0.05");
    std::vector<ON_3dPoint> a, b;
    for (int i = 0; i <= 50; ++i) a.push_back(P(0.1 * i, 0));
    for (int i = 0; i <= 50; ++i) b.push_back(P(5.5 + 0.1 * i, 0.1 * i));
    s.stroke(a);
    s.stroke(b);
    s.run.typed("");
    const auto c = s.curves();
    CHECK(c.size() == 1);
    if (c.size() != 1) return;
    CHECK(c[0]->PointAtStart().DistanceTo(a.front()) < 0.06);
    CHECK(c[0]->PointAtEnd().DistanceTo(b.back()) < 0.06);
    CHECK(dn::sketchDeviation(*c[0], a) < 0.06 && dn::sketchDeviation(*c[0], b) < 0.06);
}

TEST(sketch_5_undo_drops_the_last_stroke)
{
    Session s;
    s.run.typed("Sketch");
    std::vector<ON_3dPoint> a, b;
    for (int i = 0; i <= 50; ++i) a.push_back(P(0.1 * i, 0));
    for (int i = 0; i <= 50; ++i) b.push_back(P(5.5, 0.1 * i + 1));
    s.stroke(a);
    s.stroke(b);
    s.run.typed("Undo");
    s.run.typed("");
    const auto c = s.curves();
    CHECK(c.size() == 1);
    if (c.size() != 1) return;
    CHECK(c[0]->PointAtEnd().DistanceTo(a.back()) < 0.05);
    CHECK(everywhere(*c[0], 100, [](const ON_3dPoint& q) { return std::abs(q.y) < 0.05; }));
}

TEST(sketch_6_edge_on_view_keeps_points_near)
{
    // Looking along the plane (2 degrees off it): the point lies on the plane facing the view, not far away.
    const ON_3dVector d(0, std::cos(2 * ON_PI / 180), -std::sin(2 * ON_PI / 180));
    const ON_Line ray(P(3, -100, 0) - 0 * d, P(3, -100, 0) + d);
    const ON_3dPoint p = dn::sketchPlanePoint(ON_xy_plane, ray);
    CHECK(p.IsValid() && ON_3dVector(p).Length() < 5);
    CHECK(std::abs(ON_3dVector(p - ON_origin) * d) < 1e-9);
    // Looking straight down: where the ray meets the plane.
    const ON_3dPoint q = dn::sketchPlanePoint(ON_xy_plane, ON_Line(P(2, 3, 10), P(2, 3, 9)));
    CHECK(q.DistanceTo(P(2, 3, 0)) < 1e-12);
    // In the command, with a ray: the stroke goes on the construction plane.
    Session s;
    s.run.typed("Sketch");
    const ON_3dVector down(1, 0, -1);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 40; ++i) pts.push_back(P(0.1 * i, 0.05 * i * i * 0.1));
    s.stroke(pts, &down);
    s.run.typed("");
    const auto c = s.curves();
    CHECK(c.size() == 1 && everywhere(*c[0], 50, [](const ON_3dPoint& r) { return std::abs(r.z) < 1e-9; }));
}

TEST(sketch_7_on_sphere_lies_on_it)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto sp = addSphere(s.doc, 10);
    s.run.typed("SketchOnSurface");
    s.run.input(dn::Input::pickedFace(sp, 0, P(0, 0, 10)));
    const ON_3dVector down(0, 0, -1);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 120; ++i) {
        const double x = -6 + 12.0 * i / 120;
        pts.push_back(P(x, 2 + 1.5 * std::sin(x) + wobble(i), 20));  // clear of the pole
    }
    s.stroke(pts, &down);
    s.run.typed("");
    const auto c = s.curves();
    CHECK(!s.run.active() && c.size() == 1);
    if (c.size() != 1) return;
    CHECK(everywhere(*c[0], 400, [&](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) <= 0.5 * tol + 1e-9; }));
    CHECK(everywhere(*c[0], 50, [](const ON_3dPoint& q) { return q.z > 0; }));  // the near side, where the rays hit
    CHECK(std::abs(c[0]->PointAtStart().x + 6) < 0.05 && std::abs(c[0]->PointAtEnd().x - 6) < 0.05);
    CHECK(cvs(*c[0]) > 0 && cvs(*c[0]) < 200);  // laid on as Pull does, not hundreds of points
}

TEST(sketch_8_round_a_cylinder_closes_across_the_seam)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, 5), 10), false, false));
    const auto cyl = s.doc.add(*b);
    s.doc.setSelection({cyl});
    s.run.typed("SketchOnSurface");  // a single surface already selected: drawn on at once
    const auto loop = circle(5, 240, 0.995, 5);
    for (size_t i = 0; i < loop.size(); ++i) {
        ON_3dVector in(-loop[i].x, -loop[i].y, 0);
        in.Unitize();
        s.run.setCursorRay(ON_Line(loop[i] - 10 * in, loop[i] - 9 * in), {});
        dn::Input e;
        e.kind = dn::Input::Kind::Drag;
        e.part = i == 0 ? 0 : i + 1 == loop.size() ? 2 : 1;
        e.point = loop[i];
        s.run.input(e);
    }
    const auto c = s.curves();
    CHECK(!s.run.active() && c.size() == 1);
    if (c.size() != 1) return;
    CHECK(c[0]->IsClosed());
    CHECK(everywhere(*c[0], 400, [&](const ON_3dPoint& q) {
        return std::abs(std::hypot(q.x, q.y) - 5) <= 0.5 * tol + 1e-9 && std::abs(q.z - 5) < 0.05;
    }));
    // Round it once: the angle covers the whole circle.
    double turned = 0;
    ON_3dPoint prev = c[0]->PointAtStart();
    for (int i = 1; i <= 400; ++i) {
        const ON_3dPoint q = c[0]->PointAt(c[0]->Domain().ParameterAt(i / 400.0));
        turned += std::remainder(std::atan2(q.y, q.x) - std::atan2(prev.y, prev.x), 2 * ON_PI);
        prev = q;
    }
    CHECK(std::abs(std::abs(turned) - 2 * ON_PI) < 0.01);
}

TEST(sketch_9_off_the_surface_does_not_count)
{
    Session s;
    const auto sp = addSphere(s.doc, 10);
    s.run.typed("SketchOnSurface");
    s.run.input(dn::Input::pickedFace(sp, 0, P(0, 0, 10)));
    const ON_3dVector down(0, 0, -1);
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 150; ++i) pts.push_back(P(-15 + 30.0 * i / 150, 0.5, 20));
    s.stroke(pts, &down);
    s.run.typed("");
    const auto c = s.curves();
    CHECK(c.size() == 1);
    if (c.size() != 1) return;
    CHECK(everywhere(*c[0], 200, [](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) < 0.01; }));
    CHECK(std::abs(c[0]->PointAtStart().x) > 9 && std::abs(c[0]->PointAtEnd().x) > 9);
}

TEST(sketch_10_on_a_mesh_stays_on_it)
{
    for (const bool polyline : {false, true}) {
        Session s;
        std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, 10)));
        const ON_Mesh m = dn::closedMesh(*b, dn::meshQuality(*b, 1));
        const auto id = s.doc.add(m);
        s.doc.setSelection({id});
        s.run.typed("SketchOnPolygonMesh");
        s.run.typed("FitTolerance=0.05");
        if (polyline) s.run.typed("Output=Polyline");
        const ON_3dVector down(0, 0, -1);
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= 100; ++i) pts.push_back(P(-7 + 14.0 * i / 100, 2 * std::cos(0.3 * i), 30));
        s.stroke(pts, &down);
        s.run.typed("");
        const auto c = s.curves();
        CHECK(c.size() == 1);
        if (c.size() != 1) continue;
        const ON_Mesh* mesh = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
        if (polyline) {
            const auto* pl = ON_PolylineCurve::Cast(c[0]);
            CHECK(pl != nullptr);
            if (!pl) continue;
            bool on = true;
            for (int i = 0; i < pl->m_pline.Count(); ++i) on = on && dn::nearestOnMesh(*mesh, pl->m_pline[i]).distance < 1e-6;
            CHECK(on);
        } else {
            CHECK(cvs(*c[0]) >= 4);
            CHECK(everywhere(*c[0], 300, [&](const ON_3dPoint& q) { return dn::nearestOnMesh(*mesh, q).distance < 0.1; }));
        }
    }
}

TEST(sketch_11_a_click_alone_makes_nothing)
{
    Session s;
    s.run.typed("Sketch");
    s.stroke({P(1, 1), P(1, 1)});
    s.run.typed("");
    CHECK(!s.run.active());
    CHECK(s.curves().empty());
}

TEST(sketch_12_toolbar_words_pick_the_variants)
{
    {
        Session s;
        const auto sp = addSphere(s.doc, 10);
        s.run.start("Sketch", "on surface");
        s.run.input(dn::Input::pickedFace(sp, 0, P(0, 0, 10)));
        const ON_3dVector down(0, 0, -1);
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= 60; ++i) pts.push_back(P(-5 + 0.1 * i, 1, 20));
        s.stroke(pts, &down);
        s.run.typed("");
        const auto c = s.curves();
        CHECK(c.size() == 1 && everywhere(*c[0], 100, [](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) < 0.01; }));
    }
    {
        Session s;
        std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, 10)));
        const auto id = s.doc.add(dn::closedMesh(*b, dn::meshQuality(*b, 1)));
        s.doc.setSelection({id});
        s.run.start("Sketch", "on mesh");
        const ON_3dVector down(0, 0, -1);
        std::vector<ON_3dPoint> pts;
        for (int i = 0; i <= 60; ++i) pts.push_back(P(-5 + 0.1 * i, 1, 20));
        s.stroke(pts, &down);
        s.run.typed("");
        const auto c = s.curves();
        CHECK(c.size() == 1 && everywhere(*c[0], 100, [](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) < 0.2; }));
    }
}

TEST(sketch_fit_closed_is_periodic_within_tolerance)
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 300; ++i) {
        const double a = 2 * ON_PI * i / 300;
        pts.push_back(P((4 + std::cos(5 * a)) * std::cos(a), (4 + std::cos(5 * a)) * std::sin(a)));
    }
    const auto c = dn::fitSketch(pts, true, 0.01);
    CHECK(c && c->IsPeriodic() && c->IsClosed());
    if (!c) return;
    CHECK(dn::sketchDeviation(*c, pts) <= 0.01 + 1e-9);
    CHECK(c->CVCount() < 150);
    const auto loose = dn::fitSketch(pts, true, 0.2);
    CHECK(loose && loose->CVCount() < c->CVCount());
}
