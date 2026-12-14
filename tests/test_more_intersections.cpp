// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// IntersectSelf, IntersectTwoSets, MeshIntersect and MeshOutline (docs/commands/more_intersections.md), one test per
// acceptance row.
#include <chrono>
#include <cmath>

#include "core/CommandRunner.h"
#include "core/CrvOnSrf.h"
#include "core/Document.h"
#include "core/MeshPrimitives.h"
#include "core/MoreIntersect.h"
#include "core/ThroughPoints.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    template <class T>
    std::vector<const T*> made(std::size_t skip) const
    {
        std::vector<const T*> v;
        std::size_t i = 0;
        for (const auto& o : doc.objects())
            if (i++ >= skip)
                if (const auto* c = T::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
};

dn::ObjectId addMeshSphere(dn::Document& doc, const ON_3dPoint& c, double r, int vertical = 24, int around = 32)
{
    ON_Plane f = ON_xy_plane;
    f.origin = c;
    f.UpdateEquation();
    auto m = dn::meshEllipsoid(f, r, r, r, vertical, around);
    return doc.add(*m);
}

dn::ObjectId addPlane(dn::Document& doc, double z, double half)
{
    ON_Plane pl = ON_xy_plane;
    pl.origin = P(0, 0, z);
    pl.UpdateEquation();
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(-half, half), true);
    ps->SetExtents(1, ON_Interval(-half, half), true);
    ON_Surface* srf = ps;
    ON_Brep b;
    b.Create(srf);
    return doc.add(b);
}
}  // namespace

TEST(more_intersect_1_figure_eight_gives_one_point)
{
    Session s;
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 16; ++i) {
        const double t = 2 * ON_PI * i / 16;
        pts.push_back(P(10 * std::cos(t), 5 * std::sin(2 * t)));
    }
    auto c = dn::curveFromPoints(pts, 3, true, true);
    CHECK(c != nullptr);
    if (!c) return;
    const auto id = s.doc.add(*c);
    s.doc.setSelection({id});
    s.run.typed("IntersectSelf");
    const auto pts2 = s.made<ON_Point>(1);
    CHECK(!s.run.active() && pts2.size() == 1);
    if (pts2.size() == 1) CHECK(pts2[0]->point.DistanceTo(P(0, 0)) < 1e-3);
}

TEST(more_intersect_1b_surface_through_itself_gives_curve)
{
    // A surface folded back through itself: a loft-like sheet whose rows sweep an "alpha" in x-z, extruded along y.
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 12; ++i) {
        const double t = -1.6 + 3.2 * i / 12;
        pts.push_back(P(t * t * 4 - 4, 0, t * t * t * 3 - 5 * t));  // a nodal cubic, crossing at t = +-sqrt(5/3)
    }
    auto prof = dn::curveFromPoints(pts, 3, true, false);
    CHECK(prof != nullptr);
    if (!prof) return;
    auto* ss = new ON_SumSurface;
    CHECK(ss->Create(*prof, ON_3dVector(0, 10, 0)));
    ON_Surface* srf = ss;
    ON_Brep b;
    CHECK(b.Create(srf));
    const auto curves = dn::brepSelfIntersections(b, 1e-3);
    CHECK(!curves.empty());
    // The crossing runs along y at the profile's node.
    for (const auto& c : curves) CHECK(std::abs(c->PointAtStart().x - c->PointAtEnd().x) < 1e-2);
}

TEST(more_intersect_2_planes_and_sphere_give_three_circles)
{
    Session s;
    const auto p1 = addPlane(s.doc, -5, 20), p2 = addPlane(s.doc, 0, 20), p3 = addPlane(s.doc, 5, 20);
    std::unique_ptr<ON_Brep> sph(ON_BrepSphere(ON_Sphere(ON_origin, 10)));
    const auto sp = s.doc.add(*sph);
    s.doc.setSelection({p1, p2, p3});
    s.run.typed("IntersectTwoSets");
    CHECK(s.run.active());
    s.doc.setSelection({sp});
    s.run.typed("");
    CHECK(!s.run.active());
    const auto cs = s.made<ON_Curve>(4);
    CHECK(cs.size() == 3);
    for (const ON_Curve* c : cs) {
        CHECK(c->IsClosed());
        const ON_3dPoint q = c->PointAt(c->Domain().Mid());
        const double z = q.z;
        CHECK(std::abs(std::hypot(q.x, q.y) - std::sqrt(100 - z * z)) < 1e-2);
    }
}

TEST(more_intersect_2b_two_sets_mixes_kinds)
{
    // A line through a mesh sphere and a surface: points where it pierces them; the line set against the other set only.
    Session s;
    const auto ms = addMeshSphere(s.doc, P(0, 0, 0), 5);
    const auto pl = addPlane(s.doc, 0, 20);
    const auto ln = s.doc.add(ON_LineCurve(P(1, 1, -10), P(1, 1, 10)));
    s.doc.setSelection({ln});
    s.run.typed("IntersectTwoSets");
    s.doc.setSelection({ms, pl});
    s.run.typed("");
    const auto pts = s.made<ON_Point>(3);
    CHECK(pts.size() == 3);  // in and out of the sphere, and the plane
}

TEST(more_intersect_3_two_mesh_spheres_give_closed_polyline_on_both)
{
    Session s;
    const auto a = addMeshSphere(s.doc, P(0, 0, 0), 10);
    const auto b = addMeshSphere(s.doc, P(12, 1, 0.5), 8);
    s.doc.setSelection({a, b});
    const auto t0 = std::chrono::steady_clock::now();
    s.run.typed("MeshIntersect");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(ms < testing::loadScaled(500));
    const auto cs = s.made<ON_Curve>(2);
    CHECK(cs.size() == 1);
    if (cs.size() != 1) return;
    CHECK(cs[0]->IsClosed());
    const auto* pl = ON_PolylineCurve::Cast(cs[0]);
    CHECK(pl != nullptr);
    if (!pl) return;
    const auto* ma = ON_Mesh::Cast(s.doc.find(a)->geometry.get());
    const auto* mb = ON_Mesh::Cast(s.doc.find(b)->geometry.get());
    double worst = 0;
    for (int i = 0; i < pl->PointCount(); ++i) {
        worst = std::max(worst, dn::nearestOnMesh(*ma, pl->m_pline[i]).distance);
        worst = std::max(worst, dn::nearestOnMesh(*mb, pl->m_pline[i]).distance);
    }
    CHECK(worst < 1e-8);
    CHECK(pl->PointCount() > 20);
}

TEST(more_intersect_4_mesh_sphere_outline_top_is_circle)
{
    Session s;
    const auto a = addMeshSphere(s.doc, P(3, 4, 7), 10, 24, 48);
    s.doc.setSelection({a});
    s.run.typed("MeshOutline");
    const auto cs = s.made<ON_Curve>(1);
    CHECK(cs.size() == 1);
    if (cs.size() != 1) return;
    CHECK(cs[0]->IsClosed());
    const auto* pl = ON_PolylineCurve::Cast(cs[0]);
    CHECK(pl != nullptr);
    if (!pl) return;
    for (int i = 0; i < pl->PointCount(); ++i) {
        const ON_3dPoint q = pl->m_pline[i];
        CHECK(std::abs(q.z) < 1e-9);  // on the construction plane
        const double r = std::hypot(q.x - 3, q.y - 4);
        CHECK(r > 9.9 && r < 10.0 + 1e-9);
    }
}

TEST(more_intersect_5_plate_with_hole_outline_has_outer_and_hole)
{
    Session s;
    // A 10 x 10 grid of quads over (0..10)^2, the middle 2 x 2 left out: a hole from 4 to 6.
    ON_Mesh m;
    for (int j = 0; j <= 10; ++j)
        for (int i = 0; i <= 10; ++i) m.m_V.Append(ON_3fPoint(float(i), float(j), 0.f));
    for (int j = 0; j < 10; ++j)
        for (int i = 0; i < 10; ++i) {
            if (i >= 4 && i < 6 && j >= 4 && j < 6) continue;
            const int a = j * 11 + i;
            m.SetQuad(m.FaceCount(), a, a + 1, a + 12, a + 11);
        }
    m.ComputeVertexNormals();
    const auto id = s.doc.add(m);
    s.doc.setSelection({id});
    s.run.typed("MeshOutline");
    const auto cs = s.made<ON_Curve>(1);
    CHECK(cs.size() == 2);
    double big = 0, small = 1e9;
    for (const ON_Curve* c : cs) {
        CHECK(c->IsClosed());
        const auto* pl = ON_PolylineCurve::Cast(c);
        CHECK(pl && pl->PointCount() == 5);  // four corners, straight runs merged
        const double d = c->BoundingBox().Diagonal().Length();
        big = std::max(big, d), small = std::min(small, d);
    }
    CHECK(std::abs(big - std::sqrt(200.0)) < 1e-6);
    CHECK(std::abs(small - std::sqrt(8.0)) < 1e-6);
}

TEST(more_intersect_6_no_intersection_says_so)
{
    Session s;
    const auto a = addMeshSphere(s.doc, P(0, 0, 0), 2);
    const auto b = addMeshSphere(s.doc, P(10, 0, 0), 2);
    s.doc.setSelection({a, b});
    s.run.typed("MeshIntersect");
    CHECK(s.said.find("No intersections") != std::string::npos);
    CHECK(s.doc.objects().size() == 2);
    const auto c = s.doc.add(ON_LineCurve(P(0, 0, 0), P(1, 0, 0)));
    s.doc.setSelection({c});
    s.run.typed("IntersectSelf");
    CHECK(s.said.find("No self-intersections") != std::string::npos);
}
