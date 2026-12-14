// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OffsetCrvOnSrf and ExtendCrvOnSrf (docs/commands/offset_extend_on_srf.md), one test per acceptance row.
#include <algorithm>
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    std::vector<const ON_Curve*> made(std::size_t skip) const
    {
        std::vector<const ON_Curve*> v;
        std::size_t i = 0;
        for (const auto& o : doc.objects())
            if (i++ >= skip)
                if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
    const ON_Curve* curve(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Curve::Cast(o->geometry.get()) : nullptr;
    }
    // OffsetCrvOnSrf on curve `c` (clicked at `at`) lying on face 0 of `srf`, then the inputs typed.
    void offset(dn::ObjectId c, const ON_3dPoint& at, dn::ObjectId srf, std::initializer_list<const char*> typed)
    {
        run.typed("OffsetCrvOnSrf");
        run.input(dn::Input::pickedCurve(c, at));
        run.input(dn::Input::pickedFace(srf, 0, at));
        for (const char* t : typed) run.typed(t);
    }
    void extend(dn::ObjectId c, const ON_3dPoint& near, dn::ObjectId srf)
    {
        run.typed("ExtendCrvOnSrf");
        run.input(dn::Input::pickedCurve(c, near));
        run.input(dn::Input::pickedFace(srf, 0, near));
    }
};

dn::ObjectId addCylinder(dn::Document& doc, double r, double h)
{
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, r), h), false, false));
    return doc.add(*b);
}

dn::ObjectId addPlane(dn::Document& doc, double size)
{
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(-size / 2, size / 2), true);
    ps->SetExtents(1, ON_Interval(-size / 2, size / 2), true);
    ON_Brep b;
    b.Create(reinterpret_cast<ON_Surface*&>(ps));
    return doc.add(b);
}

template <class F>
bool everywhere(const ON_Curve& c, int n, F ok)
{
    for (int i = 0; i <= n; ++i)
        if (!ok(c.PointAt(c.Domain().ParameterAt(double(i) / n)))) return false;
    return true;
}

double angleOf(const ON_3dPoint& q) { return std::atan2(q.y, q.x); }
}  // namespace

TEST(offset_on_srf_1_cylinder_line_by_arc_length)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto cy = addCylinder(s.doc, 10, 10);
    const double a0 = 1.0;
    const ON_3dPoint top(10 * std::cos(a0), 10 * std::sin(a0), 8), bottom(10 * std::cos(a0), 10 * std::sin(a0), 2);
    const auto ln = s.doc.add(ON_LineCurve(bottom, top));
    s.offset(ln, P(top.x, top.y, 5), cy, {"5"});
    auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() == 1) {
        CHECK(everywhere(*r[0], 200, [&](const ON_3dPoint& q) { return std::abs(ON_2dVector(q.x, q.y).Length() - 10) < tol; }));
        // 5 along the circle: 0.5 radians round from the line, within 1 %.
        CHECK(everywhere(*r[0], 200, [&](const ON_3dPoint& q) { return std::abs(std::abs(angleOf(q) - a0) * 10 - 5) < 0.05; }));
        CHECK(std::abs(r[0]->PointAtStart().z - 2) < tol && std::abs(r[0]->PointAtEnd().z - 8) < tol);
    }
    // BothSides (remembered with the distance): one on each side; FlipDirection alone gives the other side.
    s.offset(ln, P(top.x, top.y, 5), cy, {"BothSides", ""});
    r = s.made(3);
    CHECK(r.size() == 2);
    if (r.size() == 2) {
        const double d1 = angleOf(r[0]->PointAtStart()) - a0, d2 = angleOf(r[1]->PointAtStart()) - a0;
        CHECK(std::abs(std::abs(d1) - 0.5) < 0.005 && std::abs(std::abs(d2) - 0.5) < 0.005 && d1 * d2 < 0);
    }
    s.run.typed("OffsetCrvOnSrf");
    s.run.input(dn::Input::pickedCurve(ln, top));
    s.run.input(dn::Input::pickedFace(cy, 0, top));
    CHECK(s.run.promptLine().find("<5>") != std::string::npos && s.run.promptLine().find("BothSides=Yes") != std::string::npos);
    s.run.typed("BothSides");
    s.run.typed("FlipDirection");
    s.run.typed("2");
    r = s.made(5);
    CHECK(r.size() == 1);
    // ThroughPoint: through a point 0.3 radians round (3 along the surface).
    const ON_3dPoint through(10 * std::cos(a0 - 0.3), 10 * std::sin(a0 - 0.3), 4);
    s.offset(ln, top, cy, {"ThroughPoint"});
    s.run.input(dn::Input::picked(through));
    r = s.made(6);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() == 1) {
        CHECK(everywhere(*r[0], 50, [&](const ON_3dPoint& q) { return std::abs(angleOf(q) - (a0 - 0.3)) < 0.003; }));
    }
}

TEST(offset_on_srf_2_sphere_latitude_arc_along_meridian)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, 10)));
    const auto sp = s.doc.add(*b);
    const double lat = ON_PI / 6;
    ON_Circle circle(ON_Plane(P(0, 0, 10 * std::sin(lat)), ON_3dVector(0, 0, 1)), 10 * std::cos(lat));
    const auto arc = s.doc.add(ON_ArcCurve(ON_Arc(circle, ON_Interval(0.5, 1.5))));
    s.offset(arc, circle.PointAt(1.0), sp, {"2"});
    const auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() != 1) return;
    CHECK(everywhere(*r[0], 200, [&](const ON_3dPoint& q) { return std::abs(ON_3dVector(q).Length() - 10) < tol; }));
    // 2 along a meridian: latitude 0.2 radians from the arc's, within 1 %; and still over the same longitudes.
    CHECK(everywhere(*r[0], 200, [&](const ON_3dPoint& q) {
        const double l = std::asin(std::clamp(q.z / ON_3dVector(q).Length(), -1.0, 1.0));
        return std::abs(std::abs(l - lat) * 10 - 2) < 0.02;
    }));
    CHECK(std::abs(angleOf(r[0]->PointAtStart()) - 0.5) < 1e-3 || std::abs(angleOf(r[0]->PointAtStart()) - 1.5) < 1e-3);
}

TEST(offset_on_srf_3_off_the_edge)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto pl = addPlane(s.doc, 10);
    // Partly off: a slanting line offset 2 toward +y; where it would pass y = 5 it is cut off.
    const auto slant = s.doc.add(ON_LineCurve(P(-4, 0), P(4, 4)));
    s.offset(slant, P(0, 2), pl, {"2"});
    auto r = s.made(2);
    CHECK(!s.run.active() && r.size() == 1);
    if (r.size() == 1) {
        CHECK(everywhere(*r[0], 100, [&](const ON_3dPoint& q) { return q.y <= 5 + tol && std::abs(q.z) < tol; }));
        CHECK(r[0]->PointAtEnd().DistanceTo(r[0]->PointAtStart()) < ON_2dVector(8, 4).Length() - 1);  // shorter
        CHECK(std::abs(r[0]->PointAtEnd().y - 5) < 1e-2 || std::abs(r[0]->PointAtStart().y - 5) < 1e-2);
    }
    CHECK(s.said.find("left out") != std::string::npos);
    // Wholly off: said, nothing made.
    const auto near = s.doc.add(ON_LineCurve(P(-4, 3), P(4, 3)));
    const std::size_t before = s.doc.objects().size();
    s.offset(near, P(0, 3), pl, {"4"});
    CHECK(!s.run.active() && s.doc.objects().size() == before);
    CHECK(s.said.find("runs off the surface everywhere") != std::string::npos);
}

TEST(extend_on_srf_4_plane_line_to_edge)
{
    Session s;
    const auto pl = addPlane(s.doc, 10);
    const auto ln = s.doc.add(ON_LineCurve(P(-2, 1), P(2, 1)));
    s.extend(ln, P(1.8, 1), pl);
    CHECK(!s.run.active());
    const auto* c = s.curve(ln);
    const auto* line = ON_LineCurve::Cast(c);
    CHECK(line != nullptr);  // one straight line, the same object
    if (c) {
        CHECK(c->PointAtStart().DistanceTo(P(-2, 1)) < 1e-9);
        CHECK(c->PointAtEnd().DistanceTo(P(5, 1)) < s.doc.absoluteTolerance());
    }
    CHECK(s.doc.objects().size() == 2);
    // Undo puts it back.
    s.run.typed("Undo");
    c = s.curve(ln);
    CHECK(c && c->PointAtEnd().DistanceTo(P(2, 1)) < 1e-9);
}

TEST(extend_on_srf_5_helix_to_top_and_bottom)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    const auto cy = addCylinder(s.doc, 10, 10);
    const auto* brep = ON_Brep::Cast(s.doc.find(cy)->geometry.get());
    // A piece of helix on the cylinder: height 3 + 2 (angle - 1), angle 1 to 2.
    auto helix = [](double t) { return P(10 * std::cos(t), 10 * std::sin(t), 3 + 2 * (t - 1)); };
    const ON_Surface& face = brep->m_F[0];
    const dn::UvPath path = [&](double t, ON_2dPoint& uv) {
        double u = 0, v = 0;
        dn::nearestOnSurface(face, helix(t), u, v);
        uv.Set(u, v);
        return true;
    };
    auto piece = dn::fitCurveOnSurface(face, path, {1, 2}, false, tol);
    CHECK(piece != nullptr);
    if (!piece) return;
    const auto h = s.doc.add(*piece);
    s.extend(h, helix(1.95), cy);   // at its end: up to the top
    s.extend(h, helix(1.05), cy);   // at its start: down to the bottom, across the cylinder's seam
    CHECK(!s.run.active());
    const auto* c = s.curve(h);
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(std::abs(c->PointAtStart().z) < tol && std::abs(c->PointAtEnd().z - 10) < tol);
    CHECK(everywhere(*c, 400, [&](const ON_3dPoint& q) { return std::abs(ON_2dVector(q.x, q.y).Length() - 10) < tol; }));
    // Still the same helix all along: the height follows the angle (taken round continuously).
    double prev = std::atan2(c->PointAtStart().y, c->PointAtStart().x), turned = prev;
    bool follows = std::abs(c->PointAtStart().z - (3 + 2 * (-0.5 - 1))) < 0.02 && std::abs(prev - (-0.5)) < 0.01;
    for (int i = 1; i <= 400; ++i) {
        const ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(i / 400.0));
        double a = std::atan2(q.y, q.x);
        while (a - prev > ON_PI) a -= 2 * ON_PI;
        while (a - prev < -ON_PI) a += 2 * ON_PI;
        turned += a - prev, prev = a;
        follows = follows && std::abs(q.z - (3 + 2 * (turned - 1))) < 0.02;
    }
    CHECK(follows);
}

TEST(on_srf_6_curve_not_on_surface_says_pull_first)
{
    Session s;
    const auto pl = addPlane(s.doc, 10);
    const auto ln = s.doc.add(ON_LineCurve(P(-2, 1, 1), P(2, 1, 1)));
    s.offset(ln, P(0, 1, 1), pl, {});
    CHECK(!s.run.active() && s.said.find("use Pull first") != std::string::npos);
    s.said.clear();
    s.extend(ln, P(2, 1, 1), pl);
    CHECK(!s.run.active() && s.said.find("use Pull first") != std::string::npos);
    CHECK(s.doc.objects().size() == 2);
}
