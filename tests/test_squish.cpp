// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Squish and Smash (docs/commands/squish.md, section 5).
#include <chrono>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveTools.h"
#include "core/Measure.h"
#include "core/SoftEdit.h"
#include "core/SplitBrep.h"
#include "core/Squish.h"
#include "testing.h"
#include "timing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// Part of a sphere of radius r round the z axis, from latitude `from` up to `to` (radians; pi/2 is the pole).
std::unique_ptr<ON_Brep> cap(double r, double from, double to)
{
    const ON_Arc a(ON_Circle(ON_Plane(P(0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis), r), ON_Interval(from, to));
    auto* s = new ON_RevSurface();
    s->m_curve = new ON_ArcCurve(a);
    s->m_axis = ON_Line(P(0, 0), P(0, 0, 1));
    s->m_angle = ON_Interval(0, 2 * ON_PI);
    s->m_t = s->m_angle;
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    b->Create(srf);
    return b;
}

// A wavy surface over 50 x 50, cv x cv control points.
std::unique_ptr<ON_Brep> wavy(int cv)
{
    ON_NurbsSurface s(3, false, 4, 4, cv, cv);
    ON_MakeClampedUniformKnotVector(4, cv, s.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, cv, s.m_knot[1], 1.0);
    for (int i = 0; i < cv; ++i)
        for (int j = 0; j < cv; ++j) {
            const double x = 50.0 * i / (cv - 1), y = 50.0 * j / (cv - 1);
            s.SetCV(i, j, P(x, y, 4 * std::sin(x / 8) * std::sin(y / 8)));
        }
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

const ON_Surface* flatSurface(const dn::SquishResult& r) { return r.faces.empty() ? nullptr : r.faces[0]->m_F[0].SurfaceOf(); }

bool lying(const ON_Brep& b)
{
    const ON_BoundingBox bb = b.BoundingBox();
    return std::abs(bb.m_min.z) < 1e-9 && std::abs(bb.m_max.z) < 1e-9;
}

// The most the lengths between neighbouring points of a 20 x 20 grid change from the surface to the flat one.
double measuredStretch(const ON_Surface& s3, const ON_Surface& s2)
{
    double worst = 0;
    const ON_Interval du = s3.Domain(0), dv = s3.Domain(1);
    for (int i = 0; i < 20; ++i)
        for (int j = 0; j < 20; ++j) {
            const double u0 = du.ParameterAt(i / 20.0), u1 = du.ParameterAt((i + 1) / 20.0), v0 = dv.ParameterAt(j / 20.0),
                         v1 = dv.ParameterAt((j + 1) / 20.0);
            for (const auto& [a, b] : {std::pair{u1, v0}, std::pair{u0, v1}}) {
                const double l3 = s3.PointAt(u0, v0).DistanceTo(s3.PointAt(a, b));
                if (l3 > 1e-6) worst = std::max(worst, std::abs(s2.PointAt(u0, v0).DistanceTo(s2.PointAt(a, b)) / l3 - 1));
            }
        }
    return worst;
}

}  // namespace

TEST(squish_1_5_shapes)
{
    const double tol = 0.001;
    // 1: a cylinder (developable): the same rectangle UnrollSrf makes, no stretch.
    std::unique_ptr<ON_Brep> cyl(ON_BrepCylinder(ON_Cylinder(ON_Circle(ON_Plane::World_xy, 10), 20), false, false));
    dn::SquishResult c = dn::squishBrep(*cyl, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(c.faces.size() == 1 && c.faces[0]->IsValid() && lying(*c.faces[0]));
    if (!c.faces.empty()) {
        const ON_BoundingBox bb = c.faces[0]->BoundingBox();
        CHECK(std::abs(bb.m_max.x - bb.m_min.x - 20 * ON_PI) < 0.02 && std::abs(bb.m_max.y - bb.m_min.y - 20) < 0.01);
    }
    CHECK(c.longer < 1e-4 && c.shorter < 1e-4 && c.folded == 0);
    // 2: a half sphere: made, not turned over, at most a quarter longer.
    auto half = cap(10, 0, ON_PI / 2);
    dn::SquishResult h = dn::squishBrep(*half, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(h.faces.size() == 1 && h.faces[0]->IsValid() && h.folded == 0 && h.longer < 0.25 && h.longer > 0.01);
    CHECK(h.areaAfter > 0 && std::abs(h.areaBefore - 200 * ON_PI) < 0.01);
    // 3: a shallow cap (30 degrees across on radius 50): under 1 %.
    auto shallow = cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2);
    dn::SquishResult s = dn::squishBrep(*shallow, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(s.faces.size() == 1 && s.longer < 0.01 && s.shorter < 0.01 && std::abs(s.areaAfter / s.areaBefore - 1) < 0.01);
    // 4: a wavy surface: made, not turned over, the stretch told as measured.
    auto w = wavy(9);
    dn::SquishResult ws = dn::squishBrep(*w, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(ws.faces.size() == 1 && ws.faces[0]->IsValid() && ws.folded == 0 && ws.average > 0.001);
    if (const ON_Surface* f = flatSurface(ws)) {
        const double m = measuredStretch(*w->m_F[0].SurfaceOf(), *f);
        CHECK(m <= std::max(ws.longer, ws.shorter) + 0.01 && m > 0.2 * std::max(ws.longer, ws.shorter));
    }
    // 5: a torus (closed both ways): cut open along its seams, made, a lot of stretch.
    ON_Brep torus;
    ON_Surface* ts = ON_Torus(ON_Plane::World_xy, 10, 3).RevSurfaceForm();
    torus.Create(ts);
    dn::SquishResult t = dn::squishBrep(torus, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(t.faces.size() == 1 && t.faces[0]->IsValid() && t.folded == 0 && std::max(t.longer, t.shorter) > 0.1);
}

TEST(squish_6_10_trims_along_smash_mesh_speed)
{
    const double tol = 0.001;
    auto shallow = cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2);
    const ON_Surface* s = shallow->m_F[0].SurfaceOf();
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    // 6: a hole in the cap: still there, the area changed about as much as without it.
    ON_3dPointArray a2, a3;
    for (int i = 0; i <= 48; ++i) {
        const double u = du.ParameterAt(0.5 + 0.06 * std::cos(2 * ON_PI * i / 48)), v = dv.ParameterAt(0.4 + 0.15 * std::sin(2 * ON_PI * i / 48));
        a2.Append(P(u, v)), a3.Append(s->PointAt(u, v));
    }
    ON_PolylineCurve uv(a2), c3(a3);
    dn::SplitResult cut = dn::splitFaces(*shallow, {dn::FaceCurve{0, &uv, &c3}}, tol);
    CHECK(cut.brep && cut.brep->m_F.Count() == 2);
    if (cut.brep)
        for (int f = 0; f < cut.brep->m_F.Count(); ++f)
            if (cut.brep->m_F[f].m_li.Count() == 2) {
                std::unique_ptr<ON_Brep> holed(cut.brep->DuplicateFace(f, false));
                dn::SquishResult r = dn::squishBrep(*holed, {}, {}, dn::SquishMode::Squish, tol);
                CHECK(r.faces.size() == 1 && r.faces[0]->m_F[0].m_li.Count() == 2 && r.faces[0]->IsValid());
                CHECK(std::abs(r.areaAfter / r.areaBefore - 1) < 0.01);
            }
    // 7: a curve and a point on the cap go along: on the flat face where their (u, v) is, the curve about as long.
    std::vector<ON_3dPoint> line;
    for (int i = 0; i <= 30; ++i) line.push_back(s->PointAt(du.ParameterAt(0.1 + 0.6 * i / 30.0), dv.ParameterAt(0.5)));
    const auto curve = dn::curveThroughPoints(line, 3, false);
    const ON_3dPoint onIt = s->PointAt(du.ParameterAt(0.3), dv.ParameterAt(0.7));
    dn::SquishResult along = dn::squishBrep(*shallow, {curve.get()}, {onIt, P(500, 500, 500)}, dn::SquishMode::Squish, tol);
    CHECK(along.curves.size() == 1 && along.points.size() == 1 && along.pointsSkipped == 1);
    if (const ON_Surface* f = flatSurface(along); f && along.points.size() == 1) {
        CHECK(along.points[0].DistanceTo(f->PointAt(du.ParameterAt(0.3), dv.ParameterAt(0.7))) < 0.01);
        const double l3 = dn::curveLength(*curve), l2 = dn::curveLength(*along.curves[0]);
        CHECK(std::abs(l2 / l3 - 1) < 0.02 && std::abs(along.curves[0]->PointAtStart().z) < 1e-9);
    }
    // 8: Smash: made, quicker, no less stretch than Squish.
    // Card 75D: each timed by its own work (CPU time when it waited for a core), not the wall clock under load.
    testing::Stopwatch clock;
    dn::SquishResult sq = dn::squishBrep(*shallow, {}, {}, dn::SquishMode::Squish, tol);
    const double squishTook = clock.work();
    clock.restart();
    dn::SquishResult sm = dn::squishBrep(*shallow, {}, {}, dn::SquishMode::Smash, tol);
    const double smashTook = clock.work();
    std::printf("  squish %.3f s, smash %.3f s\n", squishTook, smashTook);
    CHECK(sm.faces.size() == 1 && sm.faces[0]->IsValid() && smashTook < squishTook);
    CHECK(std::max(sm.longer, sm.shorter) >= std::max(sq.longer, sq.shorter) - 1e-3);
    // 9: a mesh (part of a sphere): flat, the same vertices and faces.
    ON_Mesh m;
    const int n = 20;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            const double x = -5 + 10.0 * i / n, y = -5 + 10.0 * j / n;
            m.SetVertex(i * (n + 1) + j, P(x, y, std::sqrt(100 - x * x - y * y)));
        }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) m.SetQuad(i * n + j, i * (n + 1) + j, (i + 1) * (n + 1) + j, (i + 1) * (n + 1) + j + 1, i * (n + 1) + j + 1);
    dn::SquishResult mr = dn::squishMesh(m, tol);
    CHECK(mr.mesh && mr.mesh->VertexCount() == m.VertexCount() && mr.mesh->FaceCount() == m.FaceCount() && mr.folded == 0);
    if (mr.mesh) {
        const ON_BoundingBox bb = mr.mesh->BoundingBox();
        CHECK(std::abs(bb.m_max.z) < 1e-9 && std::abs(bb.m_min.z) < 1e-9 && mr.longer < 0.1 && mr.shorter < 0.1);
    }
    // 10: a surface of 64 x 64 control points: within 2 seconds (card 75D: on an idle machine; stretched by the load).
    auto big = wavy(64);
    const testing::Stopwatch bigClock;
    dn::SquishResult bs = dn::squishBrep(*big, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(bs.faces.size() == 1);
    CHECK(bigClock.within(2, "squish of 64 x 64"));
}

TEST(squish_11_commands)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto c = doc.add(*cap(50, ON_PI / 2 - ON_PI / 12, ON_PI / 2));
    const ON_Surface* s = ON_Brep::Cast(doc.find(c)->geometry.get())->m_F[0].SurfaceOf();
    const auto pt = doc.add(ON_Point(s->PointAt(1, s->Domain(1).Mid())));
    // Squish: the cap, Enter, the point, Enter.
    run.typed("Squish");
    doc.setSelection({c});
    run.input(dn::Input::enter());
    doc.setSelection({pt});
    run.input(dn::Input::enter());
    CHECK(said.find("Squished 1 face") != std::string::npos && said.find("0 curves and 1 point taken along") != std::string::npos);
    CHECK(doc.objects().size() == 4);
    run.typed("Undo");
    CHECK(doc.objects().size() == 2);
    // Escape: nothing.
    run.typed("Squish");
    doc.setSelection({c});
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 2);
    // Smash, chosen beforehand.
    doc.setSelection({c});
    run.typed("Smash");
    CHECK(said.find("Smashed 1 face") != std::string::npos && doc.objects().size() == 3);
    run.typed("Undo");
    // A torus: a lot of stretch said.
    ON_Brep torus;
    ON_Surface* ts = ON_Torus(ON_Plane::World_xy, 10, 3).RevSurfaceForm();
    torus.Create(ts);
    doc.setSelection({doc.add(torus)});
    run.typed("Squish");
    CHECK(said.find("a lot of stretch") != std::string::npos);
    // UnrollSrf on a sphere points to Squish.
    doc.clearSelection();
    doc.setSelection({doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(40, 0), 5))))});
    run.typed("UnrollSrf");
    CHECK(said.find("Squish can press it flat") != std::string::npos);
}

TEST(squish_12_closed_round_two_poles)
{
    // An ellipsoid (closed round both its poles; fixed 2026-11-13: laid out as a rectangle, a pole stretched across
    // its whole width, "longer by 5590 %"): pressed into one leaf-like piece, both poles points of it.
    const double tol = 0.001;
    std::unique_ptr<ON_Brep> sp(ON_BrepSphere(ON_Sphere(P(0, 0), 10)));
    ON_NurbsSurface ns;
    sp->m_F[0].SurfaceOf()->GetNurbForm(ns);
    ns.Transform(ON_Xform::DiagonalTransformation(3.5, 1.5, 1.0));
    ON_Brep ell;
    ON_Surface* es = new ON_NurbsSurface(ns);
    ell.Create(es);
    dn::SquishResult r = dn::squishBrep(ell, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(r.faces.size() == 1 && r.folded == 0 && r.longer < 1.0 && r.average < 0.5);
    CHECK(r.areaAfter > 0.5 * r.areaBefore && r.areaAfter < 1.2 * r.areaBefore);
    if (const ON_Surface* f = flatSurface(r)) {
        const ON_Interval du = f->Domain(0), dv = f->Domain(1);
        for (double v : {dv[0], dv[1]})
            CHECK(f->PointAt(du[0], v).DistanceTo(f->PointAt(du.Mid(), v)) < 0.05 * std::sqrt(r.areaAfter));
    }
    // A whole sphere: made, not turned over.
    dn::SquishResult s = dn::squishBrep(*sp, {}, {}, dn::SquishMode::Squish, tol);
    CHECK(s.faces.size() == 1 && s.folded == 0 && s.longer < 1.5);
}
