// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Loft (docs/commands/loft.md, section 7).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/File3dm.h"
#include "core/DivideCreases.h"
#include "core/Loft.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_ArcCurve circleAt(double z, double r, double cx = 0) { return ON_ArcCurve(ON_Circle(ON_Plane(P(cx, 0, z), ON_3dVector(0, 0, 1)), r)); }

const ON_Surface* surfaceOf(const dn::LoftResult& r) { return r.brep && r.brep->m_F.Count() == 1 ? r.brep->m_F[0].SurfaceOf() : nullptr; }

// Distance from p to the surface: the nearest of a grid of samples, refined by Newton.
double distanceTo(const ON_Surface& s, const ON_3dPoint& p)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    double bu = du.Min(), bv = dv.Min(), best = 1e300;
    for (int i = 0; i <= 60; ++i)
        for (int j = 0; j <= 60; ++j) {
            const double u = du.ParameterAt(i / 60.0), v = dv.ParameterAt(j / 60.0);
            const double d = s.PointAt(u, v).DistanceTo(p);
            if (d < best) best = d, bu = u, bv = v;
        }
    for (int it = 0; it < 40; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        s.Ev1Der(bu, bv, q, su, sv);
        const ON_3dVector r = q - p;
        // Normal equations of the 2x2 least-squares step.
        const double a = su * su, b = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv);
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        bu = std::clamp(bu + (e * c - b * f) / det, du.Min(), du.Max());
        bv = std::clamp(bv + (a * f - b * e) / det, dv.Min(), dv.Max());
    }
    return s.PointAt(bu, bv).DistanceTo(p);
}

// Largest distance from points of `c` to the surface.
double offSection(const ON_Surface& s, const ON_Curve& c)
{
    double worst = 0;
    for (int i = 0; i <= 40; ++i) worst = std::max(worst, distanceTo(s, c.PointAt(c.Domain().ParameterAt(i / 40.0))));
    return worst;
}

// Points on the surface sampled on a grid.
template <class F> bool everywhere(const ON_Surface& s, F f)
{
    for (int i = 0; i <= 16; ++i)
        for (int j = 0; j <= 16; ++j)
            if (!f(s.PointAt(s.Domain(0).ParameterAt(i / 16.0), s.Domain(1).ParameterAt(j / 16.0)))) return false;
    return true;
}
}  // namespace

TEST(loft_1_two_circles_make_a_cylinder)
{
    const auto a = circleAt(0, 5), b = circleAt(10, 5);
    const auto r = dn::loftCurves({&a, &b}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    CHECK(s && everywhere(*s, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5) < 1e-9; }));
}

TEST(loft_2_three_circles_normal)
{
    const auto a = circleAt(0, 5), b = circleAt(10, 8), c = circleAt(20, 5);
    const auto r = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    if (!s) return;
    CHECK(offSection(*s, a) < 1e-9 && offSection(*s, b) < 1e-9 && offSection(*s, c) < 1e-9);
    // Smooth: halfway between the sections it bulges beyond the straight line between radii.
    double r5 = 0;
    for (int i = 0; i <= 16; ++i) {
        const ON_3dPoint p = s->PointAt(s->Domain(0).ParameterAt(i / 16.0), s->Domain(1).ParameterAt(0.25));
        r5 = std::max(r5, std::hypot(p.x, p.y));
    }
    CHECK(r5 > 6.5 + 1e-3);  // a ruled surface would give 6.5 at a quarter of the way
}

TEST(loft_3_three_circles_straight)
{
    const auto a = circleAt(0, 5), b = circleAt(10, 8), c = circleAt(20, 5);
    const auto r = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Straight, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    if (!s) return;
    CHECK(offSection(*s, a) < 1e-9 && offSection(*s, b) < 1e-9 && offSection(*s, c) < 1e-9);
    // Ruled: halfway between the first two the radius is exactly 6.5 (a cone between them).
    CHECK(everywhere(*s, [](const ON_3dPoint& p) {
        if (std::abs(p.z - 5) > 1e-9) return true;
        return std::abs(std::hypot(p.x, p.y) - 6.5) < 1e-9;
    }));
    const auto* ns = ON_NurbsSurface::Cast(s);
    CHECK(ns && ns->Degree(1) == 1);
}

TEST(loft_4_5_open_freeform_and_direction)
{
    auto a = dn::curveFromControlPoints({P(0, 0, 0), P(4, 3, 0), P(8, -2, 0), P(12, 1, 0)}, 3, false);
    auto b = dn::curveFromControlPoints({P(0, 1, 6), P(5, -2, 6), P(9, 4, 6), P(12, 0, 6)}, 3, false);
    auto c = dn::curveFromControlPoints({P(0, -1, 12), P(4, 2, 12), P(8, 1, 12), P(12, 2, 12)}, 3, false);
    b->Reverse();  // drawn the other way round
    const auto r = dn::loftCurves({a.get(), b.get(), c.get()}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    if (!s) return;
    CHECK(offSection(*s, *a) < 1e-9 && offSection(*s, *b) < 1e-9 && offSection(*s, *c) < 1e-9);
    // Not twisted: the surface's u = start edge runs along x = 0 (the ends of all three curves).
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    bool straightEdge = true;
    for (int j = 0; j <= 8; ++j) straightEdge = straightEdge && std::abs(s->PointAt(du.Min(), dv.ParameterAt(j / 8.0)).x) < 1e-9;
    CHECK(straightEdge);
}

TEST(loft_6_seams_lined_up)
{
    // The second circle starts on the other side and runs the other way: no twist.
    const auto a = circleAt(0, 5);
    ON_Circle cb(ON_Plane(P(0, 0, 10), ON_3dVector(0, 0, 1)), 5);
    ON_ArcCurve b(cb);
    b.Reverse();
    ON_NurbsCurve bn;
    b.GetNurbForm(bn);
    bn.ChangeClosedCurveSeam(bn.Domain().ParameterAt(0.4));
    const auto r = dn::loftCurves({&a, &bn}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    // Untwisted: still the exact cylinder.
    CHECK(s && everywhere(*s, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5) < 1e-6; }));
}

TEST(loft_7_rectangle_to_circle_keeps_corners)
{
    ON_Polyline pl;
    for (const auto& p : {P(-6, -6), P(6, -6), P(6, 6), P(-6, 6), P(-6, -6)}) pl.Append(p);
    const ON_PolylineCurve rect(pl);
    const auto circ = circleAt(10, 5);
    const auto r = dn::loftCurves({&rect, &circ}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid());
    if (!s) return;
    CHECK(offSection(*s, rect) < 1e-9 && offSection(*s, circ) < 1e-9);
    // Each corner of the rectangle is on the surface and is a crease (full knot multiplicity in u).
    const auto* ns = ON_NurbsSurface::Cast(s);
    int creases = 0;
    if (ns)
        for (int i = ns->Order(0) - 1; i < ns->CVCount(0) - 1; ++i)
            if (ns->KnotMultiplicity(0, i) >= ns->Degree(0) && ns->m_knot[0][i] > ns->Domain(0).Min() + 1e-12) ++creases;
    CHECK(creases >= 3);  // three interior corners (the fourth is at the seam)
}

TEST(loft_8_closed_ring)
{
    // Four circles standing round the z axis, closed into a ring (like a tyre).
    std::vector<ON_ArcCurve> cs;
    for (int k = 0; k < 4; ++k) {
        const double a = k * ON_PI / 2;
        const ON_3dVector out(std::cos(a), std::sin(a), 0);
        cs.emplace_back(ON_Circle(ON_Plane(ON_3dPoint::Origin + 10 * out, out, ON_3dVector(0, 0, 1)), 2));
    }
    std::vector<const ON_Curve*> v;
    for (auto& c : cs) v.push_back(&c);
    const auto r = dn::loftCurves(v, dn::LoftStyle::Normal, true, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid() && s->IsClosed(0) && s->IsClosed(1));
    // N-G2: one circle runs the other way round once matched, its arcs' weights then out of step with the others', and
    // the loft through them kinked along six lines; the circles are rebuilt smooth (within the tolerance) instead.
    if (s)
        for (auto& c : cs) {
            // A finer search than distanceTo's (its 60 x 60 start can sit across the closed surface's seam).
            double worst = 0;
            for (int i = 0; i <= 40; ++i) {
                const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 40.0));
                double best = 1e300, bu = 0, bv = 0;
                for (int a = 0; a <= 400; ++a)
                    for (int b = 0; b <= 100; ++b) {
                        const double u = s->Domain(0).ParameterAt(a / 400.0), v = s->Domain(1).ParameterAt(b / 100.0);
                        if (const double d = s->PointAt(u, v).DistanceTo(p); d < best) best = d, bu = u, bv = v;
                    }
                for (int it = 0; it < 20; ++it) {
                    ON_3dPoint q;
                    ON_3dVector su, sv;
                    s->Ev1Der(bu, bv, q, su, sv);
                    const ON_3dVector r = q - p;
                    const double A = su * su, B = su * sv, C = sv * sv, det = A * C - B * B;
                    if (std::abs(det) < 1e-300) break;
                    const double g1 = r * su, g2 = r * sv;
                    bu = std::clamp(bu - (C * g1 - B * g2) / det, s->Domain(0).Min(), s->Domain(0).Max());
                    bv = std::clamp(bv - (A * g2 - B * g1) / det, s->Domain(1).Min(), s->Domain(1).Max());
                }
                worst = std::max(worst, s->PointAt(bu, bv).DistanceTo(p));
            }
            if (worst >= 1e-3) std::printf("  ring section off %g\n", worst);
            CHECK(worst < 1e-3);
        }
    CHECK(r.brep && dn::creasesOf(r.brep->m_F[0], false, ON_PI / 180.0, nullptr).empty());
    CHECK(!dn::loftCurves({v[0], v[1]}, dn::LoftStyle::Normal, true, 0.001).brep);  // closed needs three
}

TEST(loft_9_refusals)
{
    const auto a = circleAt(0, 5);
    const ON_LineCurve l(P(0, 0), P(1, 0));
    CHECK(!dn::loftCurves({&a}, dn::LoftStyle::Normal, false, 0.001).brep);
    const auto mixed = dn::loftCurves({&a, &l}, dn::LoftStyle::Normal, false, 0.001);
    CHECK(!mixed.brep && !mixed.error.empty());
}

TEST(loft_spatial_order)
{
    const auto a = circleAt(0, 5), b = circleAt(20, 5), c = circleAt(10, 5);
    const auto o = dn::spatialOrder({&a, &b, &c});
    CHECK(o.size() == 3 && o[1] == 2 && ((o[0] == 0 && o[2] == 1) || (o[0] == 1 && o[2] == 0)));
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    const ON_Brep* brep() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* b = ON_Brep::Cast(it->geometry.get())) return b;
        return nullptr;
    }
};
// The z of the surface's v = start edge (which section the loft begins at).
double startZ(const ON_Brep& b)
{
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    return s->PointAt(s->Domain(0).Mid(), s->Domain(1).Min()).z;
}
}  // namespace

TEST(loft_command_order_options_undo)
{
    // Picked one by one during the command: that order (here 10, 0, 20 makes a zig-zag through the middle).
    Session s;
    const auto a = s.doc.add(circleAt(0, 5)), b = s.doc.add(circleAt(10, 5)), c = s.doc.add(circleAt(20, 5));
    s.run.typed("Loft");
    CHECK(s.run.active() && s.run.prompt().selectObjects);
    s.doc.select(b, true);
    s.doc.select(a, true);
    s.doc.select(c, true);
    s.run.input(dn::Input::enter());
    CHECK(s.run.active() && s.run.prompt().options.size() == 6);  // batch 19: Simplify added
    CHECK(!s.run.preview(ON_3dPoint::UnsetPoint).shapes.empty());  // a preview as soon as the curves are in
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.brep() && std::abs(startZ(*s.brep()) - 10) < 1e-9);

    // Chosen before the command (or by a box): along the row in space.
    Session t;
    const auto ta = t.doc.add(circleAt(20, 5)), tb = t.doc.add(circleAt(0, 5)), tc = t.doc.add(circleAt(10, 5));
    t.doc.setSelection({ta, tb, tc});
    t.run.typed("Loft");
    CHECK(t.run.active() && t.run.prompt().options.size() == 6);
    // Straight, then Enter (batch 19: Style steps through six styles; Straight typed by name).
    t.run.typed("Straight");
    CHECK(t.run.prompt().options[0].value == "Straight");
    t.run.input(dn::Input::enter());
    const auto* ns = t.brep() ? ON_NurbsSurface::Cast(t.brep()->m_F[0].SurfaceOf()) : nullptr;
    CHECK(ns && ns->Degree(1) == 1);
    const double z0 = t.brep() ? startZ(*t.brep()) : -1;
    CHECK(std::abs(z0) < 1e-9 || std::abs(z0 - 20) < 1e-9);  // starts at an end of the row, not the middle
    // Undo removes it; the circles stay.
    t.run.typed("Undo");
    CHECK(!t.brep() && t.doc.objects().size() == 3);
}

TEST(loft_command_refusals_and_escape)
{
    Session s;
    const auto a = s.doc.add(circleAt(0, 5)), b = s.doc.add(circleAt(10, 5));
    s.doc.setSelection({a, b});
    s.run.typed("Loft");
    s.run.chooseOption(1);  // Closed with two curves: refused
    CHECK(s.run.prompt().options[1].value == "No");
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && !s.brep());
    // One curve only: asks again.
    Session t;
    t.doc.setSelection({t.doc.add(circleAt(0, 5))});
    t.run.typed("Loft");
    CHECK(t.run.active() && t.run.prompt().selectObjects);
}

TEST(loft_12_saved_and_reopened)
{
    Session s;
    s.doc.setSelection({s.doc.add(circleAt(0, 5)), s.doc.add(circleAt(10, 8)), s.doc.add(circleAt(20, 5))});
    s.run.typed("Loft");
    s.run.input(dn::Input::enter());
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_loft.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const ON_Brep* b = nullptr;
    for (const auto& o : back.objects())
        if (const auto* bb = ON_Brep::Cast(o.geometry.get())) b = bb;
    const auto mid = circleAt(10, 8);
    CHECK(b && b->IsValid() && offSection(*b->m_F[0].SurfaceOf(), mid) < 1e-9);
    std::filesystem::remove(path);
}

TEST(loft_circle_to_smooth_closed_curve)
{
    // A circle and a periodic free-form curve share knots where both have them: the shared knot must end
    // up with the larger multiplicity (found while testing Cap).
    const auto a = circleAt(0, 5);
    std::vector<ON_3dPoint> pts;
    for (int k = 0; k < 8; ++k) pts.push_back(P(5 * std::cos(k * ON_PI / 4), 5 * std::sin(k * ON_PI / 4), 10 + (k % 2 ? 2 : -2)));
    auto top = dn::curveFromControlPoints(pts, 3, true);
    const auto r = dn::loftCurves({&a, top.get()}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* s = surfaceOf(r);
    CHECK(s && r.brep->IsValid() && offSection(*s, a) < 1e-9 && offSection(*s, *top) < 1e-9);
}

TEST(loft_offset_circles_do_not_twist)
{
    // Two equal circles far apart sideways (user report): an oblique cylinder, not an hourglass.
    // Every section halfway up is a circle of the same radius round the midpoint of the centres.
    for (const ON_3dPoint top : {P(15, 0, 10), P(-12, 9, 8), P(0, 20, 6)}) {
        const auto a = circleAt(0, 5);
        const ON_ArcCurve b(ON_Circle(ON_Plane(top, ON_3dVector(0, 0, 1)), 5));
        const auto r = dn::loftCurves({&a, &b}, dn::LoftStyle::Normal, false, 0.001);
        const ON_Surface* s = surfaceOf(r);
        CHECK(s != nullptr);
        if (!s) continue;
        const ON_3dPoint mid = 0.5 * (ON_3dPoint::Origin + top);
        bool round = true;
        for (int i = 0; i <= 16; ++i) {
            const ON_3dPoint p = s->PointAt(s->Domain(0).ParameterAt(i / 16.0), s->Domain(1).Mid());
            round = round && std::abs(std::hypot(p.x - mid.x, p.y - mid.y) - 5) < 1e-6 && std::abs(p.z - mid.z) < 1e-6;
        }
        CHECK(round);
    }
}

// The user, 2026-11-15: lofted rectangles of different proportions showed each corner twice and the middle section twice.
// Polylines with as many corners match corner to corner (one knot each), and the surface passes through every section
// with a knot there (so the section is its structure line).
TEST(loft_rectangles_one_line_each_corner)
{
    auto rect = [](double w, double h, double z, double turn) {
        ON_Polyline pl;
        for (const auto& [x, y] : {std::pair{-w, -h}, {w, -h}, {w, h}, {-w, h}, {-w, -h}}) {
            ON_3dPoint p(x, y, z);
            p.Rotate(turn, ON_3dVector::ZAxis, ON_3dPoint(0, 0, z));
            pl.Append(p);
        }
        return ON_PolylineCurve(pl);
    };
    const ON_PolylineCurve a = rect(10, 4, 0, 0), b = rect(4, 9, 15, 0.3), c = rect(12, 6, 30, 0.5);
    const dn::LoftResult r = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Normal, false, 0.001);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    ON_NurbsSurface ns;
    r.brep->m_S[0]->GetNurbForm(ns);
    // Around the sections: 4 corners, one distinct interior knot each (the seam at the ends).
    std::vector<double> distinct;
    for (int i = 0; i < ns.KnotCount(0); ++i)
        if (distinct.empty() || ns.Knot(0, i) > distinct.back() + 1e-12) distinct.push_back(ns.Knot(0, i));
    CHECK(distinct.size() == 5);  // 0, 1/4, 1/2, 3/4, 1
    // Across: a knot at the middle section, and the surface goes through it.
    CHECK(ns.Degree(1) == 3 && r.params.size() == 3);
    bool knotThere = false;
    for (int i = 0; i < ns.KnotCount(1); ++i) knotThere = knotThere || std::abs(ns.Knot(1, i) - r.params[1]) < 1e-12;
    CHECK(knotThere);
    double worst = 0;
    for (int k = 0; k <= 20; ++k) {
        const double u = ns.Domain(0).ParameterAt(k / 20.0);
        const ON_3dPoint p = ns.PointAt(u, r.params[1]);
        double best = 1e300;
        for (int i = 0; i + 1 < b.PointCount(); ++i) {
            const ON_Line seg(b.m_pline[i], b.m_pline[i + 1]);
            best = std::min(best, p.DistanceTo(seg.ClosestPointTo(p)));
        }
        worst = std::max(worst, best);
    }
    CHECK(worst < 1e-6);

    // Divided along its creases into the 4 sides, the seam's corner too (the user, 2026-11-15: it would not explode into
    // four surfaces; it came out as three, one across the seam), each face's surface its own side only.
    const dn::CreaseResult d = dn::divideAlongCreases(*r.brep, false, ON_PI / 180.0, 0.001);
    CHECK(d.brep && d.brep->m_F.Count() == 4 && d.brep->IsValid());
    if (d.brep)
        for (int f = 0; f < d.brep->m_F.Count(); ++f) {
            ON_NurbsSurface fs;
            d.brep->m_F[f].SurfaceOf()->GetNurbForm(fs);
            CHECK(fs.CVCount(0) == 2);  // one straight side of the rectangles
        }
}

// The user (2026-11-16): the seam could not be moved. A clicked point moves a closed section's seam (a square's to its
// nearest corner), FlipDirection turns a section round, Seam=Natural keeps the curves' own seams; the preview shows a dot
// and an arrow at each section's seam.
TEST(loft_seam_control)
{
    auto square = [](double z, double turn) {
        ON_Polyline pl;
        for (const auto& [x, y] : {std::pair{-5.0, -5.0}, {5.0, -5.0}, {5.0, 5.0}, {-5.0, 5.0}, {-5.0, -5.0}}) {
            ON_3dPoint p(x, y, z);
            p.Rotate(turn, ON_3dVector::ZAxis, ON_3dPoint(0, 0, z));
            pl.Append(p);
        }
        return ON_PolylineCurve(pl);
    };
    const ON_PolylineCurve a = square(0, 0), b = square(10, 0);
    std::vector<ON_NurbsCurve> m;
    std::string why;
    CHECK(dn::matchSections({&a, &b}, m, why));
    CHECK(m.size() == 2 && m[1].PointAtStart().DistanceTo(ON_3dPoint(-5, -5, 10)) < 1e-9);  // lined up: no twist
    dn::SeamControl sc;
    sc.seams = {ON_3dPoint::UnsetPoint, ON_3dPoint(4.8, -5, 10)};  // near the next corner
    sc.flip = {0, 0};
    CHECK(dn::matchSections({&a, &b}, m, why, &sc));
    CHECK(m[1].PointAtStart().DistanceTo(ON_3dPoint(5, -5, 10)) < 1e-9);  // snapped to the corner
    const ON_3dVector unturned = m[1].TangentAt(0);
    sc.flip = {0, 1};
    CHECK(dn::matchSections({&a, &b}, m, why, &sc));
    // Turned round: the same seam, the other way along the square.
    CHECK(m[1].PointAtStart().DistanceTo(ON_3dPoint(5, -5, 10)) < 1e-9 && (m[1].TangentAt(0) - unturned).Length() > 1);
    // Natural: the second section's own seam even when turned against the first.
    const ON_PolylineCurve c = square(10, ON_PI / 2);  // its first point at (5, -5)
    dn::SeamControl nat;
    nat.natural = true;
    nat.seams.assign(2, ON_3dPoint::UnsetPoint);
    nat.flip.assign(2, 0);
    CHECK(dn::matchSections({&a, &c}, m, why, &nat));
    CHECK(m[1].PointAtStart().DistanceTo(c.PointAtStart()) < 1e-9);
    CHECK(dn::matchSections({&a, &c}, m, why));
    CHECK(m[1].PointAtStart().DistanceTo(ON_3dPoint(-5, -5, 10)) < 1e-9);  // Auto lines it up instead

    // In the command: a click on the second square near (5, 5) moves its seam there; the preview's dots follow.
    Session s;
    const auto ia = s.doc.add(a), ib = s.doc.add(b);
    s.doc.setSelection({ia, ib});
    s.run.typed("Loft");
    CHECK(s.run.active() && s.run.prompt().pickCurve);
    auto pv = s.run.preview(ON_3dPoint::UnsetPoint);
    CHECK(pv.dots.size() == 2 && pv.arrows.size() == 2);
    s.run.input(dn::Input::pickedCurve(ib, ON_3dPoint(5, 4.9, 10)));
    pv = s.run.preview(ON_3dPoint::UnsetPoint);
    bool moved = false;
    for (const auto& d : pv.dots) moved = moved || d.DistanceTo(ON_3dPoint(5, 5, 10)) < 1e-9;
    CHECK(moved);
    s.run.typed("ResetSeams");
    pv = s.run.preview(ON_3dPoint::UnsetPoint);
    moved = false;
    for (const auto& d : pv.dots) moved = moved || d.DistanceTo(ON_3dPoint(5, 5, 10)) < 1e-9;
    CHECK(!moved);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
}
