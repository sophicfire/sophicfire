// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Patch, Drape, Heightfield, TweenSurfaces, SrfPtGrid and DevLoft (docs/commands/surface_patch_drape.md, section 5).
#include <chrono>
#include <algorithm>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Meshing.h"
#include "core/PatchDrape.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {

struct PSession {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    PSession()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Brep* brep(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? ON_Brep::Cast(o->geometry.get()) : nullptr;
    }
};

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    const ON_3dPoint c[8] = {ON_3dPoint(x0, y0, z0), ON_3dPoint(x1, y0, z0), ON_3dPoint(x1, y1, z0), ON_3dPoint(x0, y1, z0),
                             ON_3dPoint(x0, y0, z1), ON_3dPoint(x1, y0, z1), ON_3dPoint(x1, y1, z1), ON_3dPoint(x0, y1, z1)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

std::unique_ptr<ON_Brep> planeAt(double z, double size)
{
    ON_PlaneSurface ps(ON_Plane(ON_3dPoint(0, 0, z), ON_3dVector::ZAxis));
    ps.SetExtents(0, ON_Interval(0, size), true);
    ps.SetExtents(1, ON_Interval(0, size), true);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* raw = ps.Duplicate();
    b->Create(raw);
    return b;
}

// How far p is from the surface (nearest point).
double offSurface(const ON_Surface& s, const ON_3dPoint& p)
{
    double u = 0, v = 0;
    return dn::nearestOnSurface(s, p, u, v);
}

}  // namespace

// 1. A circle and a point above its centre: a surface whose edge follows the circle, through the point, trimmed by the
// circle.
TEST(patch_circle_and_point)
{
    PSession s;
    const double tol = s.doc.absoluteTolerance();
    const dn::ObjectId c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 10)));
    const dn::ObjectId p = s.doc.add(ON_Point(ON_3dPoint(0, 0, 5)));
    s.doc.setSelection({c, p});
    const size_t before = s.doc.objects().size();
    s.run.typed("Patch");
    s.run.input(dn::Input::enter());  // no edges
    CHECK(s.run.prompt().text.find("Enter to make") != std::string::npos);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == before + 1);
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid());
    if (!b) return;
    CHECK(b->m_F.Count() == 1 && b->m_E.Count() == 1 && b->m_T.Count() == 1);
    CHECK(b->m_T.Count() && b->m_T[0].m_iso == ON_Surface::not_iso);  // trimmed by the circle, not the surface's own edge
    const ON_Surface& srf = *b->m_F[0].SurfaceOf();
    // The edge follows the circle.
    const ON_Curve& edge = *b->m_E[0].EdgeCurveOf();
    double worst = 0;
    for (int i = 0; i <= 64; ++i) {
        const ON_3dPoint q = edge.PointAt(edge.Domain().ParameterAt(i / 64.0));
        worst = std::max(worst, std::abs(std::hypot(q.x, q.y) - 10) + std::abs(q.z));
    }
    CHECK(worst < tol);
    // The surface follows the circle and goes through the point.
    for (int i = 0; i < 16; ++i) {
        const double a = 2 * ON_PI * i / 16;
        CHECK(offSurface(srf, ON_3dPoint(10 * std::cos(a), 10 * std::sin(a), 0)) < tol);
    }
    CHECK(offSurface(srf, ON_3dPoint(0, 0, 5)) < tol);
    // It bulges up smoothly between them (no wild control points), 13 x 13 control points by default.
    const auto* n = ON_NurbsSurface::Cast(&srf);
    CHECK(n && n->CVCount(0) == 13 && n->CVCount(1) == 13);
    CHECK(s.said.find("Patch made") != std::string::npos);
    // One undo step.
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == before);
}

// Patch options: AutoTrim=No leaves the whole surface; only points make a surface over their extent; Stiffness flattens.
TEST(patch_options_and_points)
{
    PSession s;
    const dn::ObjectId c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, 10)));
    const dn::ObjectId p = s.doc.add(ON_Point(ON_3dPoint(0, 0, 5)));
    s.doc.setSelection({c, p});
    s.type({"Patch"});
    s.run.input(dn::Input::enter());
    s.type({"AutoTrim", "USpans", "6"});
    s.run.input(dn::Input::enter());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->m_F.Count() == 1 && b->m_E.Count() == 4);  // untrimmed: its four sides
    const auto* n = b ? ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf()) : nullptr;
    CHECK(n && n->CVCount(0) == 9 && n->CVCount(1) == 13);

    // Points only.
    dn::PatchInput in;
    in.points = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 1), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 1), ON_3dPoint(5, 5, 3)};
    auto r = dn::patchSurface(in, {}, ON_3dVector::ZAxis, 0.001);
    CHECK(r.brep && r.brep->IsValid() && !r.trimmed);
    CHECK(r.deviation < 0.01);
    // Stiffer: further from the points (flatter).
    dn::PatchOptions stiff;
    stiff.stiffness = 1000;
    auto r2 = dn::patchSurface(in, stiff, ON_3dVector::ZAxis, 0.001);
    CHECK(r2.brep && r2.deviation > r.deviation);
    // A line alone spans nothing.
    ON_LineCurve line(ON_3dPoint(0, 0, 0), ON_3dPoint(5, 0, 0));
    dn::PatchInput bad;
    bad.curves = {&line};
    CHECK(!dn::patchSurface(bad, {}, ON_3dVector::ZAxis, 0.001).brep);
}

// Patch with surface edges and AdjustTangency: the patch fills a square hole and leaves its edge along the face's plane.
TEST(patch_edges_tangency)
{
    PSession s;
    // A surface whose edge at x = 0 the patch meets: a strip x from -4 to 0 at z = 0.
    ON_PlaneSurface ps(ON_Plane::World_xy);
    ps.SetExtents(0, ON_Interval(-4, 0), true);
    ps.SetExtents(1, ON_Interval(0, 10), true);
    ON_Brep strip;
    ON_Surface* raw = ps.Duplicate();
    strip.Create(raw);
    const dn::ObjectId sid = s.doc.add(strip);
    const ON_Brep* sb = s.brep(sid);
    int edge = -1;
    for (int i = 0; i < sb->m_E.Count(); ++i) {
        const ON_3dPoint a = sb->m_E[i].PointAtStart(), b = sb->m_E[i].PointAtEnd();
        if (std::abs(a.x) < 1e-9 && std::abs(b.x) < 1e-9) edge = i;
    }
    CHECK(edge >= 0);
    // The far side a curve at x = 10 raised to z = 3.
    const dn::ObjectId far = s.doc.add(ON_LineCurve(ON_3dPoint(10, 0, 3), ON_3dPoint(10, 10, 3)));
    s.doc.setSelection({far});
    s.type({"Patch"});
    s.run.input(dn::Input::pickedEdge(sid, edge, ON_3dPoint(0, 5, 0)));
    s.run.input(dn::Input::enter());
    s.type({"AdjustTangency"});
    s.run.input(dn::Input::enter());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid());
    if (!b) return;
    const ON_Surface& srf = *b->m_F[0].SurfaceOf();
    CHECK(offSurface(srf, ON_3dPoint(0, 5, 0)) < 0.01);
    CHECK(offSurface(srf, ON_3dPoint(10, 5, 3)) < 0.01);
    // Leaving the strip's edge level: just past it, still close to z = 0 (tangent), well below the straight line's 0.15.
    double u = 0, v = 0;
    dn::nearestOnSurface(srf, ON_3dPoint(0.5, 5, 0), u, v);
    CHECK(srf.PointAt(u, v).z < 0.1);
}

// 2. Drape over a box: the surface lies on the box's top and on the ground round it; its highest point is the box's top.
TEST(drape_over_box)
{
    PSession s;
    s.doc.add(*box(-2, -2, 0, 2, 2, 3));
    s.type({"Drape", "-10,-10", "10,10"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid() && b->m_F.Count() == 1);
    if (!b) return;
    const auto* n = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf());
    CHECK(n != nullptr);
    if (!n) return;
    CHECK(n->CVCount(0) == 51 && n->CVCount(1) == 51);  // the spacing a fiftieth of the rectangle
    double top = -1e9, low = 1e9;
    for (int i = 0; i < n->CVCount(0); ++i)
        for (int j = 0; j < n->CVCount(1); ++j) {
            ON_3dPoint p;
            n->GetCV(i, j, p);
            top = std::max(top, p.z), low = std::min(low, p.z);
        }
    CHECK(std::abs(top - 3) < 1e-9);
    CHECK(std::abs(low) < 1e-9);
    ON_BoundingBox bb = b->BoundingBox();
    CHECK(std::abs(bb.m_max.z - 3) < 1e-6);
    // On the top in the middle, on the ground at the corners.
    const ON_Interval du = n->Domain(0), dv = n->Domain(1);
    CHECK(std::abs(n->PointAt(du.Mid(), dv.Mid()).z - 3) < 1e-9);
    CHECK(std::abs(n->PointAt(du.Min(), dv.Min()).z) < 1e-9);
    CHECK(s.said.find("Drape made") != std::string::npos);

    // Nothing below: the rectangle's own plane.
    PSession e;
    e.type({"Drape", "0,0,2", "4,4,2"});
    const ON_Brep* flat = e.brep(e.last());
    CHECK(flat && std::abs(flat->BoundingBox().m_max.z - 2) < 1e-9 && std::abs(flat->BoundingBox().m_min.z - 2) < 1e-9);
}

// 3. A picture black on the left, white on the right, Height=10: 0 on the left, 10 on the right.
TEST(heightfield_black_to_white)
{
    PSession s;
    s.run.setImageReader(nullptr, [](const std::string& path) -> std::optional<dn::GrayImage> {
        if (path != "halves.png") return std::nullopt;
        dn::GrayImage g;
        g.width = 16, g.height = 8;
        for (int y = 0; y < g.height; ++y)
            for (int x = 0; x < g.width; ++x) g.values.push_back(x < 8 ? 0.f : 1.f);
        return g;
    });
    s.type({"-Heightfield", "halves.png", "0,0", "20,10"});
    CHECK(s.run.active());
    // Height by default a fifth of the shorter side.
    bool two = false;
    for (const auto& o : s.run.prompt().options)
        if (o.name == "Height") two = o.value == "2";
    CHECK(two);
    s.type({"Height", "10"});
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b != nullptr);
    if (!b) return;
    const auto* n = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf());
    CHECK(n && n->CVCount(0) == 64 && n->CVCount(1) == 64);
    if (!n) return;
    const ON_Interval du = n->Domain(0), dv = n->Domain(1);
    for (double v : {0.0, 0.5, 1.0}) {
        const ON_3dPoint left = n->PointAt(du.Min(), dv.ParameterAt(v)), right = n->PointAt(du.Max(), dv.ParameterAt(v));
        CHECK(std::abs(left.z) < 1e-9 && std::abs(left.x) < 1e-9);
        CHECK(std::abs(right.z - 10) < 1e-9 && std::abs(right.x - 20) < 1e-9);
    }
    // Output=Mesh: a grid mesh, the same heights.
    s.type({"-Heightfield", "halves.png", "0,0", "20,10", "Output", "Columns", "5", "Rows", "3"});
    s.run.input(dn::Input::enter());
    const dn::Object* o = s.doc.find(s.last());
    const auto* m = o ? ON_Mesh::Cast(o->geometry.get()) : nullptr;
    CHECK(m && m->VertexCount() == 15 && m->FaceCount() == 8);
    // A file that cannot be read.
    s.type({"Heightfield", "missing.png"});
    CHECK(!s.run.active());
}

// 4. A plane and one 10 above it, Number=3: three surfaces at 2.5, 5 and 7.5.
TEST(tween_surfaces_three)
{
    PSession s;
    const dn::ObjectId a = s.doc.add(*planeAt(0, 10)), b = s.doc.add(*planeAt(10, 10));
    s.doc.setSelection({a, b});
    const size_t before = s.doc.objects().size();
    s.type({"TweenSurfaces", "Number", "3"});
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == before + 3);
    std::vector<double> heights;
    for (size_t k = before; k < s.doc.objects().size(); ++k) {
        const ON_BoundingBox bb = s.doc.objects()[k].geometry->BoundingBox();
        CHECK(std::abs(bb.m_max.z - bb.m_min.z) < 1e-9);
        heights.push_back(bb.m_min.z);
    }
    std::sort(heights.begin(), heights.end());
    CHECK(heights.size() == 3 && std::abs(heights[0] - 2.5) < 1e-9 && std::abs(heights[1] - 5) < 1e-9 &&
          std::abs(heights[2] - 7.5) < 1e-9);

    // Built differently (a curved surface of other degree and knots): Refit makes them alike; None says why not.
    ON_NurbsSurface bent(3, false, 4, 3, 5, 4);
    bent.MakeClampedUniformKnotVector(0, 1);
    bent.MakeClampedUniformKnotVector(1, 1);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 4; ++j) bent.SetCV(i, j, ON_3dPoint(i * 2.5, j * 10.0 / 3, 10 + (i == 2 ? 2 : 0)));
    ON_PlaneSurface flat(ON_Plane::World_xy);
    flat.SetExtents(0, ON_Interval(0, 10), true);
    flat.SetExtents(1, ON_Interval(0, 10), true);
    auto refit = dn::tweenSurfaces(flat, bent, 1, dn::TweenSrfMatch::Refit, 10);
    CHECK(refit.surfaces.size() == 1);
    if (!refit.surfaces.empty()) {
        const ON_3dPoint mid = refit.surfaces[0]->PointAt(0.5, 0.5);
        const ON_3dPoint expect = (flat.PointAt(5, 5) + bent.PointAt(bent.Domain(0).Mid(), bent.Domain(1).Mid())) / 2;
        CHECK(mid.DistanceTo(expect) < 1e-9);
    }
    CHECK(dn::tweenSurfaces(flat, bent, 1, dn::TweenSrfMatch::None, 10).surfaces.empty());
    auto sampled = dn::tweenSurfaces(flat, bent, 2, dn::TweenSrfMatch::SamplePoints, 8);
    CHECK(sampled.surfaces.size() == 2);
}

// 5. SrfPtGrid 3 x 3: a surface through all nine points.
TEST(srf_pt_grid_through)
{
    PSession s;
    s.type({"SrfPtGrid", "3", "3", "0,0,0", "5,0,1", "10,0,0", "0,5,1", "5,5,3", "10,5,1", "0,10,0", "5,10,1", "10,10,0"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.brep(s.last());
    CHECK(b && b->IsValid());
    if (!b) return;
    const ON_Surface& srf = *b->m_F[0].SurfaceOf();
    const double xyz[9][3] = {{0, 0, 0}, {5, 0, 1}, {10, 0, 0}, {0, 5, 1}, {5, 5, 3}, {10, 5, 1}, {0, 10, 0}, {5, 10, 1}, {10, 10, 0}};
    std::vector<ON_3dPoint> pts;
    for (const auto& q : xyz) pts.emplace_back(q[0], q[1], q[2]);
    for (const auto& p : pts) CHECK(offSurface(srf, p) < 1e-6);
    // Through=No: the points are its control points.
    s.type({"SrfPtGrid", "Through", "2", "2", "0,0,0", "1,0,0", "0,1,0", "1,1,1"});
    const ON_Brep* cv = s.brep(s.last());
    const auto* n = cv ? ON_NurbsSurface::Cast(cv->m_F[0].SurfaceOf()) : nullptr;
    CHECK(n && n->CVCount(0) == 2 && n->CVCount(1) == 2);
}

// 6. Two parallel lines: DevLoft gives a plane (developable, nothing off).
TEST(dev_loft_parallel_lines)
{
    PSession s;
    const dn::ObjectId a = s.doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));
    const dn::ObjectId b = s.doc.add(ON_LineCurve(ON_3dPoint(0, 5, 2), ON_3dPoint(10, 5, 2)));
    s.run.typed("DevLoft");
    s.run.input(dn::Input::pickedCurve(a, ON_3dPoint(5, 0, 0)));
    s.run.input(dn::Input::pickedCurve(b, ON_3dPoint(5, 5, 2)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    const ON_Brep* br = s.brep(s.last());
    CHECK(br && br->IsValid());
    if (!br) return;
    CHECK(br->m_F[0].SurfaceOf()->IsPlanar(nullptr, 1e-9));
    CHECK(s.said.find("unrolls flat") != std::string::npos);
    // A cone between two circles of different sizes is developable too; a twisted pair is not.
    ON_ArcCurve c1(ON_Circle(ON_Plane::World_xy, 5)), c2(ON_Circle(ON_Plane(ON_3dPoint(0, 0, 4), ON_3dVector::ZAxis), 2));
    auto cone = dn::developableLoft(c1, c2, 0.001);
    CHECK(cone.brep && cone.deviation < 0.01);
    ON_LineCurve l1(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), l2(ON_3dPoint(0, 5, 0), ON_3dPoint(10, 5, 5));
    auto twisted = dn::developableLoft(l1, l2, 0.001);
    CHECK(twisted.brep && twisted.deviation > 1);
}

// The user (2026-11-16): DevLoft between two skew lines hung DNURBS. Its partners piled up on one end of the second line,
// the edges folded back on themselves, and drawing them sampled millions of points. Now the edges run one way all along
// and the surface meshes at once.
TEST(dev_loft_skew_lines_no_fold)
{
    ON_LineCurve a(ON_3dPoint(250, 0, 0), ON_3dPoint(280, 0, 0)), b(ON_3dPoint(250, 20, 10), ON_3dPoint(270, 25, 10));
    const auto r = dn::developableLoft(a, b, 0.001);
    CHECK(r.brep && r.brep->IsValid());
    if (!r.brep) return;
    const ON_Surface* sf = r.brep->m_F[0].SurfaceOf();
    const ON_Interval U = sf->Domain(0), V = sf->Domain(1);
    bool folded = false;
    for (double v : {V.Min(), V.Max()}) {
        double last = -1e300;
        const ON_3dVector way = sf->PointAt(U.Max(), v) - sf->PointAt(U.Min(), v);
        for (int k = 0; k <= 400; ++k) {
            const double along = (sf->PointAt(U.ParameterAt(k / 400.0), v) - sf->PointAt(U.Min(), v)) * way;
            folded = folded || along < last - 1e-9;
            last = along;
        }
    }
    CHECK(!folded);
    const auto t0 = std::chrono::steady_clock::now();
    const ON_Mesh m = dn::closedMesh(*r.brep, dn::meshQuality(*r.brep, 0));
    CHECK(m.FaceCount() > 0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < testing::loadScaled(2));
}
