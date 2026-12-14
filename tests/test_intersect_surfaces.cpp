// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Surface intersection and Intersect (docs/commands/boolean.md, step one).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <tuple>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Loft.h"
#include "core/SurfaceIntersect.h"
#include "core/Snap.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double kTol = 0.001;

std::unique_ptr<ON_Brep> box(double x0, double y0, double z0, double x1, double y1, double z1)
{
    ON_Polyline pl;
    for (const auto& p : {P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0), P(x0, y0, z0)}) pl.Append(p);
    std::string why;
    return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, z1 - z0), true, kTol, why);
}
std::unique_ptr<ON_Brep> cylinder(const ON_Plane& base, double r, double h)
{
    std::string why;
    return dn::extrudeCurve(ON_ArcCurve(ON_Circle(base, r)), h * base.zaxis, true, kTol, why);
}
std::unique_ptr<ON_Brep> sphere(double r)
{
    const ON_Arc half(ON_Circle(ON_Plane(P(0, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), r), ON_PI);
    const ON_ArcCurve hc(ON_Arc(P(0, 0, -r), P(r, 0, 0), P(0, 0, r)));
    std::string why;
    return dn::revolveCurve(hc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, kTol, why);
}

// Distance to a face's surface: Newton from each of the closest grid samples (a closed surface's seam
// can stop a single start at the domain edge).
double toSurface(const ON_Surface& s, const ON_3dPoint& p)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    std::vector<std::tuple<double, double, double>> starts;
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 40; ++j) {
            const double u = du.ParameterAt(i / 40.0), v = dv.ParameterAt(j / 40.0);
            starts.emplace_back(s.PointAt(u, v).DistanceTo(p), u, v);
        }
    std::sort(starts.begin(), starts.end());
    double best = 1e300;
    for (size_t k = 0; k < std::min<size_t>(6, starts.size()); ++k) {
        double bu = std::get<1>(starts[k]), bv = std::get<2>(starts[k]);
        for (int it = 0; it < 40; ++it) {
            ON_3dPoint q;
            ON_3dVector su, sv;
            s.Ev1Der(bu, bv, q, su, sv);
            const ON_3dVector r = q - p;
            const double a = su * su, b = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv);
            const double det = a * c - b * b;
            if (std::abs(det) < 1e-300) break;
            bu = std::clamp(bu + (e * c - b * f) / det, du.Min(), du.Max());
            bv = std::clamp(bv + (a * f - b * e) / det, dv.Min(), dv.Max());
        }
        best = std::min(best, s.PointAt(bu, bv).DistanceTo(p));
    }
    return best;
}
double toBrep(const ON_Brep& b, const ON_3dPoint& p)
{
    double best = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) best = std::min(best, toSurface(*b.m_F[i].SurfaceOf(), p));
    return best;
}
// The worst distance of the curves' points from either brep.
double worstOff(const dn::SurfaceHits& h, const ON_Brep& a, const ON_Brep& b)
{
    double worst = 0;
    for (const auto& c : h.curves)
        for (int i = 0; i <= 100; ++i) {
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 100.0));
            worst = std::max({worst, toBrep(a, p), toBrep(b, p)});
        }
    return worst;
}
}  // namespace

TEST(ssi_1_two_boxes)
{
    auto a = box(0, 0, 0, 10, 10, 10), b = box(5, 5, 5, 15, 15, 15);
    const auto h = dn::intersectBreps(*a, *b, kTol);
    CHECK(h.curves.size() == 1 && h.curves[0]->IsClosed());
    CHECK(worstOff(h, *a, *b) < kTol);
}

TEST(ssi_2_cylinder_and_slanted_plane)
{
    auto cyl = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 5, 20);
    ON_Plane slant(P(0, 0, 10), ON_3dVector(1, 0, 0), ON_3dVector(0, std::cos(0.5), std::sin(0.5)));
    ON_Polyline sq;
    for (const auto& uv : {std::pair{-12.0, -12.0}, {12.0, -12.0}, {12.0, 12.0}, {-12.0, 12.0}, {-12.0, -12.0}}) sq.Append(slant.PointAt(uv.first, uv.second));
    const ON_PolylineCurve edge(sq);
    auto plane = dn::planarSurfaces({&edge}, ON_3dVector::ZAxis, kTol);
    const auto h = dn::intersectBreps(*cyl, *plane.breps[0], kTol);
    CHECK(h.curves.size() == 1 && h.curves[0]->IsClosed());
    CHECK(worstOff(h, *cyl, *plane.breps[0]) < kTol);
}

TEST(ssi_3_crossing_cylinders)
{
    auto a = cylinder(ON_Plane(P(0, 0, -15), ON_3dVector(0, 0, 1)), 5, 30);
    auto b = cylinder(ON_Plane(P(-15, 0, 0), ON_3dVector(1, 0, 0)), 4, 30);
    const auto h = dn::intersectBreps(*a, *b, kTol);
    CHECK(h.curves.size() == 2);
    CHECK(worstOff(h, *a, *b) < kTol);
}

TEST(ssi_4_sphere_and_plane)
{
    auto s = sphere(5);
    ON_Polyline sq;
    for (const auto& p : {P(-8, -8, 2), P(8, -8, 2), P(8, 8, 2), P(-8, 8, 2), P(-8, -8, 2)}) sq.Append(p);
    const ON_PolylineCurve edge(sq);
    auto plane = dn::planarSurfaces({&edge}, ON_3dVector::ZAxis, kTol);
    const auto h = dn::intersectBreps(*s, *plane.breps[0], kTol);
    CHECK(h.curves.size() == 1 && h.curves[0]->IsClosed());
    bool round = !h.curves.empty();
    for (int i = 0; round && i <= 50; ++i) {
        const ON_3dPoint p = h.curves[0]->PointAt(h.curves[0]->Domain().ParameterAt(i / 50.0));
        round = std::abs(std::hypot(p.x, p.y) - std::sqrt(21.0)) < kTol && std::abs(p.z - 2) < kTol;
    }
    CHECK(round);
}

TEST(ssi_5_loft_and_sphere)
{
    const ON_ArcCurve c0(ON_Circle(P(0, 0, -6), 3)), c1(ON_Circle(P(0, 0, 0), 6)), c2(ON_Circle(P(0, 0, 6), 3));
    auto vase = dn::loftCurves({&c0, &c1, &c2}, dn::LoftStyle::Normal, false, kTol);
    auto s = sphere(6.5);  // the vase leaves the sphere near its two ends
    const auto h = dn::intersectBreps(*vase.brep, *s, kTol);
    CHECK(h.curves.size() == 2);
    for (const auto& c : h.curves) CHECK(c->IsClosed());
    CHECK(worstOff(h, *vase.brep, *s) < kTol);
}

TEST(ssi_6_apart)
{
    auto a = box(0, 0, 0, 10, 10, 10), b = box(20, 0, 0, 30, 10, 10);
    CHECK(dn::intersectBreps(*a, *b, kTol).curves.empty());
}

TEST(ssi_7_light_and_quick)
{
    // An ellipse should not need hundreds of control points, nor take long.
    auto cyl = cylinder(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 5, 20);
    ON_Plane slant(P(0, 0, 10), ON_3dVector(1, 0, 0), ON_3dVector(0, std::cos(0.5), std::sin(0.5)));
    ON_Polyline sq;
    for (const auto& uv : {std::pair{-12.0, -12.0}, {12.0, -12.0}, {12.0, 12.0}, {-12.0, 12.0}, {-12.0, -12.0}}) sq.Append(slant.PointAt(uv.first, uv.second));
    const ON_PolylineCurve edge(sq);
    auto plane = dn::planarSurfaces({&edge}, ON_3dVector::ZAxis, kTol);
    const auto t0 = std::chrono::steady_clock::now();
    const auto h = dn::intersectBreps(*cyl, *plane.breps[0], kTol);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK(h.curves.size() == 1);
    const auto* nc = h.curves.empty() ? nullptr : ON_NurbsCurve::Cast(h.curves[0].get());
    std::fprintf(stderr, "  ellipse: %d control points, %.1f ms\n", nc ? nc->CVCount() : -1, ms);
    CHECK(nc && nc->CVCount() < 100);
    CHECK(ms < testing::loadScaled(300));
}

TEST(intersect_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    run.onMessage([&](const std::string& m) { said = m; });
    auto a = box(0, 0, 0, 10, 10, 10), b = box(5, 5, 5, 15, 15, 15);
    const auto ia = doc.add(*a), ib = doc.add(*b);
    const ON_LineCurve line(P(2, 2, -5), P(2, 2, 20));  // pierces the first box twice
    const auto il = doc.add(line);
    // Two boxes: one closed curve, selected; the boxes stay.
    doc.setSelection({ia, ib});
    run.typed("Intersect");
    CHECK(!run.active() && doc.objects().size() == 4 && said.find("1 intersection curve made") != std::string::npos);
    CHECK(doc.selected().size() == 1 && !doc.isSelected(ia) && !doc.isSelected(ib));
    const dn::ObjectId curve = doc.selected().empty() ? 0 : doc.selected()[0];
    const auto* c = curve ? ON_Curve::Cast(doc.find(curve)->geometry.get()) : nullptr;
    CHECK(c && c->IsClosed());
    // A curve and a box: two point objects (docs/commands/draw_partials_finish.md; before, they were only counted).
    doc.setSelection({il, ia});
    run.typed("Intersect");
    CHECK(said.find("2 intersection points") != std::string::npos && doc.objects().size() == 6);
    for (dn::ObjectId id : doc.selected()) CHECK(ON_Point::Cast(doc.find(id)->geometry.get()) != nullptr);
    // Selecting after starting; apart: nothing.
    auto far = box(50, 50, 50, 60, 60, 60);
    const auto ifar = doc.add(*far);
    doc.clearSelection();
    run.typed("Intersect");
    CHECK(run.active());
    doc.setSelection({ia, ifar});
    run.typed("");
    CHECK(!run.active() && said == "No intersections.");
    // Undo takes the points, then the curve away again (the last Intersect added nothing).
    run.typed("Undo");
    run.typed("Undo");
    CHECK(!doc.find(curve) && doc.find(ifar) && doc.find(ia) && doc.find(ib));
}

TEST(ssi_8_cylinder_half_in_box_any_seam)
{
    // A cylinder standing on a box's side face, half inside: wherever its seam falls, the result is one
    // closed loop (two half circles and two vertical lines), with no gap at the seam.
    auto bx = box(0, 0, 0, 10, 10, 10);
    for (double turn : {0.0, 0.5, 1.0, 1.6, 1.65, 2.0, ON_PI, 3.5, 4.0, 4.65, 4.7, 5.5}) {
        ON_Plane base(P(10, 5, -5), ON_3dVector(0, 0, 1));
        base.Rotate(turn, base.zaxis);
        auto cyl = cylinder(base, 3, 20);
        const auto h = dn::intersectBreps(*bx, *cyl, kTol);
        const double len = h.curves.size() == 1 ? dn::arcLength(*h.curves[0], h.curves[0]->Domain().Min(), h.curves[0]->Domain().Max()) : -1;
        CHECK(h.curves.size() == 1 && h.curves[0]->IsClosed());
        CHECK(std::abs(len - (6 * ON_PI + 20)) < 0.01);
        CHECK(worstOff(h, *bx, *cyl) < kTol);
    }
}

TEST(ssi_9_cylinder_flush_with_box_bottom)
{
    // Same, but both stand on z = 0 (the cylinder's bottom edge lies in the box's bottom face).
    auto bx = box(0, 0, 0, 10, 10, 10);
    for (double turn : {0.0, 1.6, 1.65, ON_PI, 4.65}) {
        ON_Plane base(P(10, 5, 0), ON_3dVector(0, 0, 1));
        base.Rotate(turn, base.zaxis);
        auto cyl = cylinder(base, 3, 15);
        const auto h = dn::intersectBreps(*bx, *cyl, kTol);
        double len = 0;
        for (const auto& c : h.curves) len += dn::arcLength(*c, c->Domain().Min(), c->Domain().Max());
        // The loop (half circles at z = 0 and 10, two vertical lines) plus where the bottom disc crosses
        // the box's side face (a 6 long line at z = 0, on the box's bottom face too).
        CHECK(h.curves.size() == 2 && h.curves[0]->IsClosed());
        CHECK(std::abs(len - (6 * ON_PI + 26)) < 0.01);
        CHECK(worstOff(h, *bx, *cyl) < kTol);
    }
}

TEST(snap_stays_quick_with_intersection_curves)
{
    // Dragging (gumball, Move) looks for snaps at every mouse move: with free-form intersection curves
    // around, Int must not intersect every pair of curves each time, only those near the cursor.
    dn::Document doc;
    auto bx = box(0, 0, 0, 10, 10, 10);
    auto cyl = cylinder(ON_Plane(P(10, 5, 0), ON_3dVector(0, 0, 1)), 3, 15);
    doc.add(*bx);
    const auto ic = doc.add(*cyl);
    auto h = dn::intersectBreps(*bx, *cyl, kTol);
    for (auto& c : h.curves) doc.add(*c);
    dn::SnapSettings st;
    st.on = {dn::SnapKind::End, dn::SnapKind::Near, dn::SnapKind::Mid, dn::SnapKind::Cen, dn::SnapKind::Int,
             dn::SnapKind::Perp, dn::SnapKind::Quad};
    const dn::Projector pr = [](const ON_3dPoint& p) { return ON_2dPoint(400 + 20 * (p.x - 0.5 * p.y), 400 - 20 * (p.z + 0.3 * p.y)); };
    const ON_3dPoint on = h.curves[0]->PointAt(h.curves[0]->Domain().ParameterAt(0.3));
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) {
        dn::findSnap(doc, pr, ON_2dPoint(300 + 5 * i, 300), st, std::nullopt, {}, {}, {ic});
        CHECK(dn::findSnap(doc, pr, pr(on), st, std::nullopt, {}, {}, {ic}));  // still snaps on the curve
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
    CHECK(ms < testing::loadScaled(8));
}

namespace {
// How far each cut's parameter curves, put on their faces, stray from the cut's curve in space.
double trimsOff(const dn::BrepCuts& cuts, const ON_Brep& a, const ON_Brep& b)
{
    double worst = 0;
    for (const auto& c : cuts.cuts) {
        for (int side = 0; side < 2; ++side) {
            const ON_Curve& uv = side == 0 ? *c.uvA : *c.uvB;
            const ON_Surface& s = *(side == 0 ? a.m_F[c.faceA] : b.m_F[c.faceB]).SurfaceOf();
            for (int i = 0; i <= 200; ++i) {
                const ON_3dPoint q = uv.PointAt(uv.Domain().ParameterAt(i / 200.0));
                const ON_3dPoint p = s.PointAt(q.x, q.y);
                worst = std::max(worst, p.DistanceTo(c.curve->PointAt(dn::closestParameter(*c.curve, p))));
            }
            // Ends meet the space curve's ends.
            const ON_3dPoint s0 = s.PointAt(uv.PointAtStart().x, uv.PointAtStart().y);
            const ON_3dPoint s1 = s.PointAt(uv.PointAtEnd().x, uv.PointAtEnd().y);
            worst = std::max({worst, s0.DistanceTo(c.curve->PointAtStart()), s1.DistanceTo(c.curve->PointAtEnd())});
        }
    }
    return worst;
}
}  // namespace

TEST(ssi_10_trims_land_on_the_curves)
{
    auto cyl = cylinder(ON_Plane(P(10, 5, -5), ON_3dVector(0, 0, 1)), 3, 20);
    auto bx = box(0, 0, 0, 10, 10, 10);
    const auto c1 = dn::cutsBetween(*bx, *cyl, kTol);
    CHECK(c1.cuts.size() >= 4 && trimsOff(c1, *bx, *cyl) < kTol);
    auto a = cylinder(ON_Plane(P(0, 0, -10), ON_3dVector(0, 0, 1)), 4, 20);
    auto b = cylinder(ON_Plane(P(-10, 0, 0), ON_3dVector(1, 0, 0)), 3, 20);
    const auto c2 = dn::cutsBetween(*a, *b, kTol);
    CHECK(!c2.cuts.empty() && trimsOff(c2, *a, *b) < kTol);
    const ON_ArcCurve r0(ON_Circle(P(0, 0, -6), 3)), r1(ON_Circle(P(0, 0, 0), 6)), r2(ON_Circle(P(0, 0, 6), 3));
    auto vase = dn::loftCurves({&r0, &r1, &r2}, dn::LoftStyle::Normal, false, kTol);
    auto s = sphere(6.5);
    const auto c3 = dn::cutsBetween(*vase.brep, *s, kTol);
    CHECK(!c3.cuts.empty() && trimsOff(c3, *vase.brep, *s) < kTol);
}
