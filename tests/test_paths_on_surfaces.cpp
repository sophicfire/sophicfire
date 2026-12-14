// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShortPath, PolylineOnMesh and Catenary (docs/commands/paths_on_surfaces.md), one test per acceptance row.
#include <chrono>
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/PathsOnSurfaces.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    const ON_Curve* last() const
    {
        const ON_Curve* c = nullptr;
        for (const auto& o : doc.objects())
            if (const auto* k = ON_Curve::Cast(o.geometry.get())) c = k;
        return c;
    }
    // ShortPath on face 0 of `srf` between two points on it, as a user clicks them.
    double shortPath(dn::ObjectId srf, const ON_3dPoint& a, const ON_3dPoint& b)
    {
        run.typed("ShortPath");
        run.input(dn::Input::pickedFace(srf, 0, a));
        const auto t0 = std::chrono::steady_clock::now();
        run.input(dn::Input::pickedFace(srf, 0, a));
        run.input(dn::Input::pickedFace(srf, 0, b));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return ms;
    }
};

double lengthOf(const ON_Curve& c)
{
    return dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
}

template <class F>
bool everywhere(const ON_Curve& c, int n, F ok)
{
    for (int i = 0; i <= n; ++i)
        if (!ok(c.PointAt(c.Domain().ParameterAt(double(i) / n)))) return false;
    return true;
}
}  // namespace

TEST(short_path_1_cylinder_gives_helix_of_unrolled_length)
{
    Session s;
    const double r = 5;
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, r), 20), false, false));
    const auto id = s.doc.add(*b);
    const double th = 2.0;  // radians apart
    const ON_3dPoint a(r, 0, 2), e(r * std::cos(th), r * std::sin(th), 15);
    const double ms = s.shortPath(id, a, e);
    const ON_Curve* c = s.last();
    CHECK(!s.run.active() && c != nullptr);
    if (!c) return;
    CHECK(ms < testing::loadScaled(1000));
    CHECK(ON_NurbsCurve::Cast(c) && ON_NurbsCurve::Cast(c)->CVCount() <= 70);  // not heavier than it needs
    const double unrolled = std::hypot(r * th, 13.0);
    CHECK(std::abs(lengthOf(*c) - unrolled) / unrolled < 0.005);
    const double tol = s.doc.absoluteTolerance();
    CHECK(c->PointAtStart().DistanceTo(a) < tol && c->PointAtEnd().DistanceTo(e) < tol);
    // A helix: height grows evenly with the angle round.
    CHECK(everywhere(*c, 60, [&](const ON_3dPoint& q) {
        double ang = std::atan2(q.y, q.x);
        if (ang < -0.1) ang += 2 * ON_PI;
        const double z = 2 + 13 * ang / th;
        return std::abs(std::hypot(q.x, q.y) - r) < tol && std::abs(q.z - z) < 0.02;
    }));
}

TEST(short_path_1b_cylinder_goes_the_short_way_round_the_seam)
{
    Session s;
    const double r = 5;
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_xy_plane, r), 20), false, false));
    const auto id = s.doc.add(*b);
    const ON_3dPoint a(r * std::cos(-0.5), r * std::sin(-0.5), 4), e(r * std::cos(0.6), r * std::sin(0.6), 9);
    s.shortPath(id, a, e);
    const ON_Curve* c = s.last();
    CHECK(c != nullptr);
    if (c) CHECK(std::abs(lengthOf(*c) - std::hypot(r * 1.1, 5.0)) / std::hypot(r * 1.1, 5.0) < 0.005);
}

TEST(short_path_2_sphere_gives_great_circle_arc)
{
    Session s;
    const double r = 10;
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(ON_origin, r)));
    const auto id = s.doc.add(*b);
    ON_3dVector da(1, 0.2, 0.5), db(-0.3, 1, -0.4);
    da.Unitize(), db.Unitize();
    const ON_3dPoint a = ON_3dPoint::Origin + r * da, e = ON_3dPoint::Origin + r * db;
    const double ms = s.shortPath(id, a, e);
    CHECK(ms < testing::loadScaled(1000));
    const ON_Curve* c = s.last();
    CHECK(c != nullptr);
    if (!c) return;
    const double tol = s.doc.absoluteTolerance();
    ON_3dVector n = ON_CrossProduct(da, db);
    n.Unitize();
    CHECK(everywhere(*c, 100, [&](const ON_3dPoint& q) { return std::abs(n * ON_3dVector(q)) < 0.01 && std::abs(ON_3dVector(q).Length() - r) < tol; }));
    const double arc = r * std::acos(da * db);
    CHECK(std::abs(lengthOf(*c) - arc) / arc < 0.005);
}

TEST(short_path_3_plane_with_hole_goes_round_it)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    ON_Polyline box;
    box.Append(P(-10, -10)), box.Append(P(10, -10)), box.Append(P(10, 10)), box.Append(P(-10, 10)), box.Append(P(-10, -10));
    ON_PolylineCurve outer(box);
    ON_ArcCurve hole(ON_Circle(ON_xy_plane, 3));
    auto ps = dn::planarSurfaces({&outer, &hole}, ON_3dVector::ZAxis, tol);
    CHECK(ps.breps.size() == 1);
    if (ps.breps.size() != 1) return;
    const auto id = s.doc.add(*ps.breps[0]);
    const ON_3dPoint a(-8, 0.3, 0), e(8, -0.2, 0);
    const double ms = s.shortPath(id, a, e);
    CHECK(ms < testing::loadScaled(1000));
    const ON_Curve* c = s.last();
    CHECK(c != nullptr);
    if (!c) return;
    CHECK(ON_NurbsCurve::Cast(c) && ON_NurbsCurve::Cast(c)->CVCount() <= 140);
    CHECK(everywhere(*c, 400, [&](const ON_3dPoint& q) { return std::hypot(q.x, q.y) > 3 - 0.01; }));
    // Round the hole: tangent lines and an arc, so not much longer than that.
    const double straight = a.DistanceTo(e);
    CHECK(lengthOf(*c) > straight && lengthOf(*c) < straight + 2.0);
}

TEST(polyline_on_mesh_4_three_points_on_mesh_sphere)
{
    Session s;
    auto m = dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 16, 24);
    const auto id = s.doc.add(*m);
    const auto* mesh = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    s.doc.setSelection({id});
    s.run.typed("PolylineOnMesh");
    CHECK(s.run.active());
    for (const ON_3dPoint& q : {P(10, 0, 0), P(0, 10, 3), P(-6, 2, 8)}) {
        const auto n = dn::nearestOnMesh(*mesh, q);
        s.run.input(dn::Input::pickedFace(id, n.face, n.point));
    }
    s.run.typed("");
    const auto* c = ON_PolylineCurve::Cast(s.last());
    CHECK(!s.run.active() && c != nullptr);
    if (!c) return;
    CHECK(c->PointCount() > 6);  // a point where it crosses each mesh edge
    double worst = 0;
    for (int i = 0; i < c->PointCount(); ++i) worst = std::max(worst, dn::nearestOnMesh(*mesh, c->m_pline[i]).distance);
    CHECK(worst < 1e-9);
    // Straight across each face: the middle of each segment lies on the mesh too.
    double mid = 0;
    for (int i = 1; i < c->PointCount(); ++i)
        mid = std::max(mid, dn::nearestOnMesh(*mesh, 0.5 * (c->m_pline[i - 1] + c->m_pline[i])).distance);
    CHECK(mid < 1e-9);
}

TEST(polyline_on_mesh_4b_closed_and_undo)
{
    Session s;
    auto m = dn::meshEllipsoid(ON_xy_plane, 10, 10, 10, 16, 24);
    const auto id = s.doc.add(*m);
    const auto* mesh = ON_Mesh::Cast(s.doc.find(id)->geometry.get());
    s.doc.setSelection({id});
    s.run.typed("PolylineOnMesh");
    for (const ON_3dPoint& q : {P(10, 0, 0), P(0, 10, 3), P(0, 0, 10), P(-6, 2, 8)}) {
        const auto n = dn::nearestOnMesh(*mesh, q);
        s.run.input(dn::Input::pickedFace(id, n.face, n.point));
    }
    s.run.typed("Undo");
    s.run.typed("Closed");
    s.run.typed("");
    const auto* c = ON_PolylineCurve::Cast(s.last());
    CHECK(c && c->IsClosed());
    if (c) CHECK(c->m_pline[0].DistanceTo(dn::nearestOnMesh(*mesh, P(10, 0, 0)).point) < 1e-9);
}

TEST(catenary_5_length_12_between_0_and_10)
{
    Session s;
    s.run.typed("Catenary");
    s.run.typed("0,0,0");
    s.run.typed("10,0,0");
    s.run.typed("Length");
    s.run.typed("12");
    const ON_Curve* c = s.last();
    CHECK(!s.run.active() && c != nullptr);
    if (!c) return;
    const double tol = s.doc.absoluteTolerance();
    CHECK(std::abs(lengthOf(*c) - 12) < tol);
    CHECK(ON_NurbsCurve::Cast(c) != nullptr);
    // The lowest point in the middle, hanging down the construction plane's -Z (here in the xz plane).
    double lowT = 0, lowZ = 1e9;
    for (int i = 0; i <= 1000; ++i) {
        const double t = c->Domain().ParameterAt(i / 1000.0);
        if (c->PointAt(t).z < lowZ) lowZ = c->PointAt(t).z, lowT = t;
    }
    CHECK(std::abs(c->PointAt(lowT).x - 5) < 0.02 && lowZ < -2);
    CHECK(everywhere(*c, 100, [](const ON_3dPoint& q) { return std::abs(q.y) < 1e-9; }));
}

TEST(catenary_5c_from_length_variant_asks_for_length)
{
    Session s;
    s.run.start("Catenary", "From Length");
    s.run.typed("0,0,0");
    s.run.typed("10,0,0");
    CHECK(s.run.active() && s.run.prompt().text.find("Length") != std::string::npos);
    s.run.typed("12");
    const ON_Curve* c = s.last();
    CHECK(!s.run.active() && c != nullptr);
    if (c) CHECK(std::abs(lengthOf(*c) - 12) < s.doc.absoluteTolerance());
}

TEST(catenary_5b_through_a_sag_point_and_bad_length)
{
    Session s;
    const double tol = s.doc.absoluteTolerance();
    std::string why;
    const double L = dn::catenaryLengthThrough(P(0, 0, 0), P(10, 0, 4), -ON_3dVector::ZAxis, P(3, 0, -1), why);
    CHECK(std::isfinite(L));
    auto c = dn::catenary(P(0, 0, 0), P(10, 0, 4), -ON_3dVector::ZAxis, L, tol, why);
    CHECK(c != nullptr);
    if (c) CHECK(c->PointAt(dn::closestParameter(*c, P(3, 0, -1))).DistanceTo(P(3, 0, -1)) < tol);
    // Through the command: the sag point clicked.
    s.run.typed("Catenary");
    s.run.typed("0,0,0");
    s.run.typed("10,0,4");
    s.run.input(dn::Input::picked(P(3, 0, -1)));
    CHECK(!s.run.active() && s.last() != nullptr);
    // Too short: said, and nothing made.
    CHECK(dn::catenary(P(0, 0, 0), P(10, 0, 0), -ON_3dVector::ZAxis, 9, tol, why) == nullptr && !why.empty());
}
