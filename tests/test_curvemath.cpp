// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Closest point, intersections and arc length on free-form curves
// (docs/commands/freeform_intersect.md, section 6, items 1-5).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
// An S-shaped cubic: crosses the x axis three times.
std::unique_ptr<ON_NurbsCurve> sCurve()
{
    return dn::curveFromControlPoints({P(0, -5), P(4, 12), P(8, -12), P(12, 5)}, 3, false);
}
}  // namespace

TEST(cmath_1_closest_point_is_perpendicular)
{
    const auto c = sCurve();
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> x(-3, 15), y(-8, 8);
    for (int i = 0; i < 20; ++i) {
        const ON_3dPoint p = P(x(rng), y(rng));
        const double t = dn::closestParameter(*c, p);
        const ON_3dPoint q = c->PointAt(t);
        // Inside the curve: the connecting line is perpendicular to the tangent; at an end it may not be.
        const bool atEnd = t <= c->Domain().Min() + 1e-12 || t >= c->Domain().Max() - 1e-12;
        if (!atEnd) {
            ON_3dVector tan = c->TangentAt(t), r = p - q;
            CHECK(r.Length() < 1e-12 || std::abs(tan * r) / r.Length() < 1e-9);
        }
        // Never farther than the best of a dense sampling.
        double dense = ON_DBL_MAX;
        for (int k = 0; k <= 20000; ++k) dense = std::min(dense, c->PointAt(c->Domain().ParameterAt(k / 20000.0)).DistanceTo(p));
        CHECK(q.DistanceTo(p) <= dense + 1e-12);
    }
}

// 2026-12-26: a curve of straight pieces (a wall's edge that leans one way and then the other). By a corner the search
// stayed on the wrong piece or jumped from one to the other: check called good walls not valid.
TEST(cmath_1b_closest_point_at_kinks)
{
    std::mt19937 rng(11);
    std::uniform_real_distribution<double> x(-1, 1);
    auto any = [&] { return ON_3dPoint(x(rng), x(rng), x(rng)); };
    int farther = 0, off = 0;
    for (int n = 0; n < 60; ++n) {
        // Four pieces going up, as an edge cut at five heights; degree 3 with full knots every other time.
        std::vector<ON_3dPoint> corner;
        for (int i = 0; i < 5; ++i) corner.push_back(ON_3dPoint((n % 3 == 0 && i == 0 ? 20 : 1) * x(rng), x(rng), 0.5 * i));  // a long piece beside short ones
        ON_NurbsCurve c;
        CHECK(c.CreateClampedUniformNurbs(3, 2, 5, corner.data()));
        if (n % 2) c.IncreaseDegree(3);
        for (int k = 0; k < 40; ++k) {
            // On the curve: at its corners, just before one, along it; then beside it.
            const bool on = k < 25;
            const ON_3dPoint p = k < 5 ? corner[size_t(k)] : k < 10 ? c.PointAt(c.Domain().ParameterAt(0.25 - 0.001 * (k - 4))) : on ? c.PointAt(c.Domain().ParameterAt(k / 25.0)) : any() + ON_3dVector(0, 0, 1);
            const double d = c.PointAt(dn::closestParameter(c, p)).DistanceTo(p);
            if (on && d > 1e-9) ++off;
            double exact = ON_DBL_MAX;
            for (size_t i = 0; i + 1 < corner.size(); ++i) {
                const ON_Line l(corner[i], corner[i + 1]);
                double t = 0;
                l.ClosestPointTo(p, &t);
                exact = std::min(exact, l.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p));
            }
            if (d > exact + 1e-7) ++farther;
        }
    }
    std::printf("    2400 points: %d on the curve and not found there, %d farther than the nearest\n", off, farther);
    CHECK(off == 0);
    CHECK(farther == 0);
}

TEST(cmath_2_free_form_and_line)
{
    const auto c = sCurve();
    const ON_LineCurve l(P(-5, 0), P(20, 0));
    const auto hits = dn::intersectCurves(*c, l, 0.001);
    CHECK(hits.size() == 3);
    for (const auto& h : hits) {
        CHECK(c->PointAt(h.ta).DistanceTo(l.PointAt(h.tb)) < 1e-9);
        CHECK(std::abs(c->PointAt(h.ta).y) < 1e-9);
    }
}

TEST(cmath_3_free_form_and_circle)
{
    const auto c = sCurve();
    const ON_ArcCurve circle(ON_Circle(P(6, 0), 3));
    const auto hits = dn::intersectCurves(*c, circle, 0.001);
    CHECK(hits.size() >= 2);
    for (const auto& h : hits) {
        CHECK(std::abs(c->PointAt(h.ta).DistanceTo(P(6, 0)) - 3) < 1e-9);
        CHECK(c->PointAt(h.ta).DistanceTo(circle.PointAt(h.tb)) < 1e-9);
    }
}

TEST(cmath_4_two_free_form_curves)
{
    const auto c = sCurve();
    const auto d = dn::curveFromControlPoints({P(-2, 6), P(5, -6), P(9, 8), P(14, -4)}, 3, false);
    const auto hits = dn::intersectCurves(*c, *d, 0.001);
    CHECK(!hits.empty());
    for (const auto& h : hits) CHECK(c->PointAt(h.ta).DistanceTo(d->PointAt(h.tb)) < 1e-9);
}

TEST(cmath_5_touching)
{
    // A parabola-like cubic touching the line y = 0 at its lowest point.
    const auto c = dn::curveFromControlPoints({P(-4, 4), P(-1, -2), P(1, -2), P(4, 4)}, 3, false);
    const double tMid = c->Domain().Mid();
    const double low = c->PointAt(tMid).y;  // the lowest point, by symmetry
    const ON_LineCurve l(P(-10, low), P(10, low));
    const auto hits = dn::intersectCurves(*c, l, 0.001);
    CHECK(hits.size() == 1);
    CHECK(hits.size() == 1 && hits[0].point.DistanceTo(c->PointAt(tMid)) < 0.001);
}

TEST(cmath_6_middle_by_arc_length)
{
    const auto c = dn::curveFromControlPoints({P(0, 0), P(1, 8), P(2, 0), P(12, 0)}, 3, false);  // uneven speed
    const double t = dn::middleParameter(*c);
    const ON_Interval d = c->Domain();
    CHECK(std::abs(dn::arcLength(*c, d.Min(), t) - dn::arcLength(*c, t, d.Max())) < 1e-6);
    // Arc length against a fine polyline.
    double poly = 0;
    for (int k = 1; k <= 200000; ++k) poly += c->PointAt(d.ParameterAt((k - 1) / 200000.0)).DistanceTo(c->PointAt(d.ParameterAt(k / 200000.0)));
    CHECK(std::abs(dn::arcLength(*c, d.Min(), d.Max()) - poly) < 1e-6);
    // A circle's length is 2 pi r.
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 5));
    CHECK(std::abs(dn::arcLength(circle, circle.Domain().Min(), circle.Domain().Max()) - 10 * ON_PI) < 1e-9);
}

// ---- Trim, Split and Extend with free-form curves (items 6-8)
#include "core/CommandRunner.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId add(const ON_Curve& c) { return doc.add(c); }
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
};
}  // namespace

TEST(cmath_7_trim_a_free_form_curve)
{
    Session s;
    const auto c = s.add(*sCurve());
    const auto l = s.add(ON_LineCurve(P(-5, 0), P(20, 0)));
    s.doc.setSelection({l});
    s.type({"Trim"});
    // Cut away the curve's first piece, up to where it first crosses the line.
    s.pick(c, sCurve()->PointAt(sCurve()->Domain().ParameterAt(0.02)));
    s.type({""});
    const auto* nc = ON_NurbsCurve::Cast(s.geo(c));
    CHECK(nc && nc->IsValid() && std::abs(nc->PointAtStart().y) < 1e-9 && nc->PointAtEnd().DistanceTo(P(12, 5)) < 1e-9);
    // A free-form curve as the cutter: trim the line's right end at the curve's last crossing.
    Session t;
    const auto c2 = t.add(*sCurve());
    const auto l2 = t.add(ON_LineCurve(P(-5, 0), P(20, 0)));
    t.doc.setSelection({c2});
    t.type({"Trim"});
    t.pick(l2, P(18, 0));
    t.type({""});
    const auto* line = ON_LineCurve::Cast(t.geo(l2));
    const auto hits = dn::intersectCurves(*sCurve(), ON_LineCurve(P(-5, 0), P(20, 0)), 0.001);
    CHECK(line && hits.size() == 3 && line->m_line.to.DistanceTo(hits.back().point) < 1e-9);
}

TEST(cmath_8_split_free_form_and_with_free_form)
{
    Session s;
    const auto c = s.add(*sCurve());
    const auto l = s.add(ON_LineCurve(P(-5, 0), P(20, 0)));
    s.doc.setSelection({c, l});
    s.type({"Split", ""});
    CHECK(s.doc.objects().size() == 8);  // the curve in 4 pieces, the line in 4
    int nurbs = 0;
    for (const auto& o : s.doc.objects()) {
        CHECK(o.geometry->IsValid());
        nurbs += ON_NurbsCurve::Cast(o.geometry.get()) ? 1 : 0;
    }
    CHECK(nurbs == 4);
    // A closed free-form curve split by a line: two open pieces, one across its seam.
    Session t;
    const auto loop = dn::curveFromControlPoints({P(0, 0), P(10, 0), P(12, 8), P(5, 12), P(-2, 8)}, 3, true);
    const auto lc = t.add(*loop);
    const auto cutter = t.add(ON_LineCurve(P(-10, 5), P(20, 5)));
    t.doc.setSelection({lc});
    t.doc.setSelection({lc});
    t.type({"Split"});
    t.doc.setSelection({cutter});
    t.type({""});
    CHECK(t.doc.objects().size() == 3);
    for (const auto& o : t.doc.objects())
        if (o.id != cutter) {
            const auto* piece = ON_Curve::Cast(o.geometry.get());
            CHECK(piece && !piece->IsClosed() && std::abs(piece->PointAtStart().y - 5) < 1e-9 &&
                  std::abs(piece->PointAtEnd().y - 5) < 1e-9);
        }
}

TEST(cmath_9_extend_to_and_along_free_form)
{
    // To a free-form boundary.
    Session s;
    const auto c = s.add(*dn::curveFromControlPoints({P(10, -10), P(14, -3), P(8, 3), P(12, 10)}, 3, false));
    const auto l = s.add(ON_LineCurve(P(0, 0), P(3, 0)));
    s.doc.setSelection({c});
    s.type({"Extend"});
    s.pick(l, P(2.5, 0));
    s.type({""});
    const auto* line = ON_LineCurve::Cast(s.geo(l));
    CHECK(line && std::abs(line->m_line.to.y) < 1e-12);
    const double t = line ? dn::closestParameter(*ON_Curve::Cast(s.geo(c)), line->m_line.to) : 0;
    CHECK(line && ON_Curve::Cast(s.geo(c))->PointAt(t).DistanceTo(line->m_line.to) < 1e-9);
    // A free-form curve's end along its tangent (Type=Line).
    Session t2;
    const auto f = t2.add(*sCurve());
    t2.add(ON_LineCurve(P(20, -100), P(20, 100)));  // the end tangent climbs steeply: (4, 17)
    t2.type({"Extend", ""});
    t2.pick(f, P(12, 5));
    CHECK(t2.run.active() && ON_NurbsCurve::Cast(t2.geo(f)));  // Natural: refused, with advice
    t2.type({"Type"});
    t2.pick(f, P(12, 5));
    t2.type({"Extend", ""});
    t2.type({"Type", ""});  // leave Type=Natural for later tests
    const auto* pc = ON_PolyCurve::Cast(t2.geo(f));
    CHECK(pc && pc->Count() == 2 && std::abs(pc->PointAtEnd().x - 20) < 1e-9);
    const ON_Curve* a = pc ? pc->SegmentCurve(0) : nullptr;
    const ON_Curve* b = pc ? pc->SegmentCurve(1) : nullptr;
    CHECK(a && b && (a->TangentAt(a->Domain()[1]) - b->TangentAt(b->Domain()[0])).Length() < 1e-9);
}

// ---- snaps on free-form curves (item 9)
#include "core/Snap.h"

TEST(cmath_10_snaps_on_free_form)
{
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    Session s;
    const auto c = sCurve();
    s.add(*c);
    // Mid: equal arc length on both sides.
    dn::SnapSettings mid;
    mid.on = {dn::SnapKind::Mid};
    const double tm = dn::middleParameter(*c);
    auto r = dn::findSnap(s.doc, top, top(c->PointAt(tm)) + ON_2dVector(2, 1), mid);
    CHECK(r.kind == dn::SnapKind::Mid);
    const double tr = dn::closestParameter(*c, r.point);
    CHECK(std::abs(dn::arcLength(*c, c->Domain().Min(), tr) - dn::arcLength(*c, tr, c->Domain().Max())) < 1e-6);
    // Int with a line: on both.
    s.add(ON_LineCurve(P(-5, 0), P(20, 0)));
    const auto hits = dn::intersectCurves(*c, ON_LineCurve(P(-5, 0), P(20, 0)), 0.001);
    dn::SnapSettings in;
    in.on = {dn::SnapKind::Int};
    r = dn::findSnap(s.doc, top, top(hits[1].point) + ON_2dVector(2, 2), in);
    CHECK(r.kind == dn::SnapKind::Int && std::abs(r.point.y) < 1e-9 && r.point.DistanceTo(hits[1].point) < 1e-9);
    // Int with a circle.
    Session t;
    t.add(*c);
    t.add(ON_ArcCurve(ON_Circle(P(6, 0), 3)));
    const auto ch = dn::intersectCurves(*c, ON_ArcCurve(ON_Circle(P(6, 0), 3)), 0.001);
    r = dn::findSnap(t.doc, top, top(ch[0].point) + ON_2dVector(1, 1), in);
    CHECK(r.kind == dn::SnapKind::Int && std::abs(r.point.DistanceTo(P(6, 0)) - 3) < 1e-9);
    // Perp from a point: the foot is a true perpendicular.
    dn::SnapSettings perp;
    perp.on = {dn::SnapKind::Perp};
    const ON_3dPoint from = P(3, 5);  // above the first hump: its nearest point is inside the curve
    const double tf = dn::closestParameter(*c, from);
    r = dn::findSnap(s.doc, top, top(c->PointAt(tf)) + ON_2dVector(1, 1), perp, from);
    CHECK(r.kind == dn::SnapKind::Perp);
    const ON_3dVector tan = c->TangentAt(dn::closestParameter(*c, r.point));
    CHECK(std::abs(tan * (r.point - from)) / (r.point - from).Length() < 1e-9);
}
