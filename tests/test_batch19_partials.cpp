// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Batch 19: the partial commands finished (docs/commands/loft.md 第 11 节, revolve.md 第 9 节, sweep1.md 第 11 节,
// extrude_crv.md 第 11 节, move_face.md 第 7 节, move_copy.md 第 14 节, rotate_scale_mirror.md 第 15 节, points_on.md
// 第 11 节, rev_cloud.md 第 7 节).
#include <algorithm>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Loft.h"
#include "core/MoveFace.h"
#include "core/Rebuild.h"
#include "core/RevCloud.h"
#include "core/SoftEdit.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
ON_ArcCurve circleAt(double z, double r) { return ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, z), ON_3dVector(0, 0, 1)), r)); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Brep* lastBrep() const
    {
        for (auto it = doc.objects().rbegin(); it != doc.objects().rend(); ++it)
            if (const auto* b = ON_Brep::Cast(it->geometry.get())) return b;
        return nullptr;
    }
    int count() const { return int(doc.objects().size()); }
};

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
        const double a = su * su, b = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv);
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        bu = std::clamp(bu + (e * c - b * f) / det, du.Min(), du.Max());
        bv = std::clamp(bv + (a * f - b * e) / det, dv.Min(), dv.Max());
    }
    return s.PointAt(bu, bv).DistanceTo(p);
}
double offSection(const ON_Surface& s, const ON_Curve& c)
{
    double worst = 0;
    for (int i = 0; i <= 40; ++i) worst = std::max(worst, distanceTo(s, c.PointAt(c.Domain().ParameterAt(i / 40.0))));
    return worst;
}
// Every sampled point of every face of `b` passes `f`.
template <class F> bool everywhere(const ON_Brep& b, F f)
{
    for (int k = 0; k < b.m_F.Count(); ++k) {
        const ON_Surface* s = b.m_F[k].SurfaceOf();
        for (int i = 0; i <= 12; ++i)
            for (int j = 0; j <= 12; ++j)
                if (!f(s->PointAt(s->Domain(0).ParameterAt(i / 12.0), s->Domain(1).ParameterAt(j / 12.0)))) return false;
    }
    return true;
}
const ON_Surface* single(const dn::LoftResult& r) { return r.brep && r.brep->m_F.Count() == 1 ? r.brep->m_F[0].SurfaceOf() : nullptr; }
}  // namespace

// ---- Loft (docs/commands/loft.md 第 11 节) ----

TEST(b19_loft_loose_passes_first_and_last_only)
{
    const ON_ArcCurve a = circleAt(0, 5), b = circleAt(10, 8), c = circleAt(20, 5);
    dn::LoftResult r = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Loose, false, 0.001);
    const ON_Surface* s = single(r);
    CHECK(s != nullptr);
    if (!s) return;
    CHECK(offSection(*s, a) < 1e-9);
    CHECK(offSection(*s, c) < 1e-9);
    CHECK(offSection(*s, b) > 0.1);  // the middle section only pulls the surface
    const ON_3dPoint mid = s->PointAt(s->Domain(0).Mid(), s->Domain(1).Mid());
    const double r10 = std::hypot(mid.x, mid.y);
    CHECK(r10 > 5 && r10 < 8);
    // Closed Loose: a periodic ring through none of the sections exactly, but valid.
    const ON_ArcCurve d = circleAt(10, 2);
    dn::LoftResult ring = dn::loftCurves({&a, &b, &c, &d}, dn::LoftStyle::Loose, true, 0.001);
    CHECK(ring.brep && ring.brep->IsValid());
}

TEST(b19_loft_tight_and_uniform_spacing)
{
    const ON_ArcCurve a = circleAt(0, 5), b = circleAt(2, 6), c = circleAt(20, 5);
    dn::LoftResult n = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Normal, false, 0.001);
    dn::LoftResult t = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Tight, false, 0.001);
    dn::LoftResult u = dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Uniform, false, 0.001);
    for (const auto* r : {&n, &t, &u}) {
        const ON_Surface* s = single(*r);
        CHECK(s != nullptr);
        if (!s) continue;
        CHECK(offSection(*s, a) < 1e-6 && offSection(*s, b) < 1e-6 && offSection(*s, c) < 1e-6);
    }
    CHECK(n.params.size() == 3 && t.params.size() == 3 && u.params.size() == 3);
    if (u.params.size() == 3) CHECK(std::abs(u.params[1] - 0.5) < 1e-12);
    if (n.params.size() == 3 && t.params.size() == 3) CHECK(t.params[1] > n.params[1] + 0.05);
}

TEST(b19_loft_developable_keeps_tangent_plane)
{
    // A quarter circle and, above it, a quarter ellipse: rulings join points where their tangents are parallel.
    const ON_ArcCurve a(ON_Arc(ON_Circle(ON_xy_plane, 10), ON_PI / 2));
    ON_NurbsCurve b;
    ON_Ellipse(ON_Plane(P(0, 0, 5), ON_3dVector(0, 0, 1)), 4, 8).GetNurbForm(b);
    b.Trim(ON_Interval(b.Domain().Min(), b.Domain().ParameterAt(0.25)));
    CHECK(b.PointAtEnd().DistanceTo(P(0, 8, 5)) < 1e-9);
    dn::LoftResult r = dn::loftCurves({&a, &b}, dn::LoftStyle::Developable, false, 0.001);
    const ON_Surface* s = single(r);
    CHECK(s != nullptr);
    if (!s) return;
    const auto* ns = ON_NurbsSurface::Cast(s);
    CHECK(ns && ns->Degree(1) == 1);  // ruled across
    auto turnAlongRulings = [](const ON_Surface& sf) {
        double worst = 0;
        for (int i = 1; i < 20; ++i) {
            const double u = sf.Domain(0).ParameterAt(i / 20.0);
            ON_3dVector n0 = sf.NormalAt(u, sf.Domain(1).Min()), n1 = sf.NormalAt(u, sf.Domain(1).Max());
            n0.Unitize(), n1.Unitize();
            worst = std::max(worst, (n0 - n1).Length());
        }
        return worst;
    };
    CHECK(turnAlongRulings(*s) < 0.02);  // the normal does not turn along a ruling: it unrolls flat
    CHECK(offSection(*s, a) < 0.01 && offSection(*s, b) < 0.01);
    // The same two curves lofted Normal (straight between them, matched by parameter) twist along the rulings.
    const dn::LoftResult plain = dn::loftCurves({&a, &b}, dn::LoftStyle::Normal, false, 0.001);
    const ON_Surface* ps = single(plain);
    CHECK(ps && turnAlongRulings(*ps) > 0.05);
    // Curves in one plane: the straight loft (any ruling keeps the plane).
    const ON_LineCurve c(P(0, 0, 0), P(10, 0, 0)), d(P(0, 5, 0), P(10, 8, 0));
    const dn::LoftResult flat = dn::loftCurves({&c, &d}, dn::LoftStyle::Developable, false, 0.001);
    CHECK(single(flat) != nullptr);
    // A line and an arc over it have no such rulings from end to end: refused with the reason.
    ON_Arc over;
    over.Create(P(0, 5, 5), P(5, 7, 5), P(10, 5, 5));
    const ON_ArcCurve oc(over);
    dn::LoftResult no = dn::loftCurves({&c, &oc}, dn::LoftStyle::Developable, false, 0.001);
    CHECK(!no.brep && !no.error.empty());
}

TEST(b19_loft_to_a_point_is_a_cone)
{
    const ON_ArcCurve a = circleAt(0, 5);
    dn::LoftEnds ends;
    ends.end = P(0, 0, 10);
    dn::LoftResult r = dn::loftCurves({&a}, dn::LoftStyle::Normal, false, 0.001, nullptr, &ends);
    CHECK(r.brep && r.brep->IsValid());
    if (!r.brep) return;
    CHECK(everywhere(*r.brep, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5 * (1 - p.z / 10)) < 1e-6; }));
    // Closed is refused with a point.
    const ON_ArcCurve b = circleAt(5, 4), c = circleAt(8, 2);
    CHECK(!dn::loftCurves({&a, &b, &c}, dn::LoftStyle::Normal, true, 0.001, nullptr, &ends).brep);

    // In the command: a point object picked with the curves goes to the nearer end.
    Session s;
    const dn::ObjectId pt = s.doc.add(ON_Point(P(0, 0, -10)));
    const dn::ObjectId c0 = s.doc.add(circleAt(0, 5)), c1 = s.doc.add(circleAt(10, 3));
    s.run.typed("Loft");
    s.doc.select(c0);
    s.doc.select(c1);
    s.doc.select(pt);
    s.type({"", ""});
    CHECK(!s.run.active());
    const ON_Brep* b2 = s.lastBrep();
    CHECK(b2 && b2->IsValid());
    if (b2) CHECK(std::abs(b2->BoundingBox().m_min.z + 10) < 1e-6);
}

TEST(b19_loft_styles_and_simplify_in_the_command)
{
    Session s;
    const dn::ObjectId c0 = s.doc.add(circleAt(0, 5)), c1 = s.doc.add(circleAt(10, 8)), c2 = s.doc.add(circleAt(20, 5));
    s.run.typed("Loft");
    s.doc.select(c0), s.doc.select(c1), s.doc.select(c2);
    s.run.typed("");
    CHECK(s.run.promptLine().find("Style=Normal") != std::string::npos);
    s.run.typed("Style");
    CHECK(s.run.promptLine().find("Style=Loose") != std::string::npos);
    s.run.typed("Uniform");
    CHECK(s.run.promptLine().find("Style=Uniform") != std::string::npos);
    s.type({"Simplify", "RebuildPoints", "6"});
    CHECK(s.run.promptLine().find("RebuildPoints=6") != std::string::npos);
    s.run.typed("");
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b->IsValid());
    if (b) {
        ON_NurbsSurface ns;
        CHECK(b->m_F[0].GetNurbForm(ns) && !ns.IsRational());  // rebuilt sections: no weights
        const ON_ArcCurve mid = circleAt(10, 8);
        CHECK(offSection(*b->m_F[0].SurfaceOf(), mid) < 0.1);
    }
}

// ---- Revolve (docs/commands/revolve.md 第 9 节) ----

TEST(b19_revolve_start_angle)
{
    Session s;
    const dn::ObjectId c = s.doc.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)));
    s.doc.setSelection({c});
    s.type({"Revolve", "0,0,0", "0,0,1", "StartAngle", "90", "90"});
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b != nullptr);
    if (b) CHECK(everywhere(*b, [](const ON_3dPoint& p) { return p.x < 1e-9 && p.y > -1e-9; }));  // the second quarter
}

TEST(b19_revolve_deformable)
{
    Session s;
    const dn::ObjectId c = s.doc.add(ON_LineCurve(P(5, 0, 0), P(5, 0, 10)));
    s.doc.setSelection({c});
    s.type({"Revolve", "0,0,0", "0,0,1", "Deformable", "PointCount", "12", ""});
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b->IsValid());
    if (!b) return;
    const auto* ns = ON_NurbsSurface::Cast(b->m_F[0].SurfaceOf());
    CHECK(ns && !ns->IsRational() && ns->Degree(0) == 3);
    if (ns) CHECK(ns->CVCount(0) - (ns->IsPeriodic(0) ? 3 : 0) == 12);
    CHECK(everywhere(*b, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 5) < 0.01; }));
}

TEST(b19_revolve_split_at_tangents_and_axes_and_delete_input)
{
    // A line carrying on into a tangent arc: one face with SplitAtTangents=No.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(5, 0, 0), P(5, 0, 5)));
    ON_Arc arc(ON_Plane(P(3, 0, 5), ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)), 2.0, ON_PI / 2);
    pc.Append(new ON_ArcCurve(arc));
    std::string why;
    dn::RevolveOptions opt;
    auto split = dn::revolveCurve(pc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why, &opt);
    opt.splitAtTangents = false;
    auto whole = dn::revolveCurve(pc, ON_Line(P(0, 0, 0), P(0, 0, 1)), 2 * ON_PI, 0.001, why, &opt);
    CHECK(split && whole);
    if (split && whole) {
        CHECK(split->m_F.Count() == 2);
        CHECK(whole->m_F.Count() == 1 && whole->IsValid());
    }
    // XAxis: the construction plane's x axis; DeleteInput takes the profile away.
    Session s;
    const dn::ObjectId c = s.doc.add(ON_LineCurve(P(0, 5, 0), P(10, 5, 0)));
    s.doc.setSelection({c});
    s.type({"Revolve", "XAxis", "DeleteInput", ""});
    CHECK(!s.run.active());
    CHECK(s.doc.find(c) == nullptr);
    const ON_Brep* b = s.lastBrep();
    CHECK(b != nullptr);
    if (b) CHECK(everywhere(*b, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.y, p.z) - 5) < 1e-9; }));
}

// ---- ExtrudeCrv (docs/commands/extrude_crv.md 第 11 节) ----

TEST(b19_extrude_split_at_tangents_and_delete_input)
{
    Session s;
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
    ON_Arc arc(ON_Plane(P(10, 3), ON_3dVector(0, -1, 0), ON_3dVector(1, 0, 0)), 3.0, ON_PI / 2);
    pc.Append(new ON_ArcCurve(arc));
    const dn::ObjectId c = s.doc.add(pc);
    s.doc.setSelection({c});
    s.type({"ExtrudeCrv", "5"});
    const ON_Brep* split = s.lastBrep();
    CHECK(split && split->m_F.Count() == 2);
    s.doc.setSelection({c});
    s.type({"ExtrudeCrv", "SplitAtTangents", "DeleteInput", "5"});
    CHECK(!s.run.active());
    const ON_Brep* one = s.lastBrep();
    CHECK(one && one->m_F.Count() == 1 && one->IsValid());
    CHECK(s.doc.find(c) == nullptr);
}

TEST(b19_extrude_to_boundary_and_base_point)
{
    Session s;
    // A sloping plane z = 5 + 0.2 x above the line.
    ON_Plane slope(P(0, 0, 5), ON_3dVector(-0.2, 0, 1));
    auto* ps = new ON_PlaneSurface(slope);
    ps->SetExtents(0, ON_Interval(-30, 30), true);
    ps->SetExtents(1, ON_Interval(-30, 30), true);
    ON_Brep board;
    ON_Surface* raw = ps;
    board.Create(raw);
    const dn::ObjectId bd = s.doc.add(board);
    const dn::ObjectId c = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setSelection({c});
    s.type({"ExtrudeCrv", "ToBoundary"});
    s.doc.select(bd);
    s.run.typed("");
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b != s.doc.find(bd)->geometry.get() && b->IsValid());
    if (b) {
        // Its edges (the face is trimmed by the boundary): from z = 0 up to the slope, highest 7 at x = 10.
        double top = -1e300, low = 1e300;
        bool under = true;
        for (int e = 0; e < b->m_E.Count(); ++e)
            for (int i = 0; i <= 20; ++i) {
                const ON_3dPoint p = b->m_E[e].PointAt(b->m_E[e].Domain().ParameterAt(i / 20.0));
                top = std::max(top, p.z), low = std::min(low, p.z);
                under = under && p.z <= 5 + 0.2 * p.x + 0.01;
            }
        CHECK(std::abs(top - 7) < 0.01 && std::abs(low) < 1e-6 && under);
    }
    // SetBasePoint: the distance measured from the base point along the direction.
    Session t;
    const dn::ObjectId l = t.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    t.doc.setSelection({l});
    t.type({"ExtrudeCrv", "SetBasePoint", "0,0,3", "0,0,8"});
    CHECK(!t.run.active());
    const ON_Brep* e = t.lastBrep();
    CHECK(e != nullptr);
    if (e) CHECK(std::abs(e->BoundingBox().m_max.z - 5) < 1e-9);
}

// ---- Sweep1 (docs/commands/sweep1.md 第 11 节) ----

TEST(b19_sweep_align_with_surface)
{
    // A cylinder round the x axis and a wavy rail on it; the profile stands out along the cylinder's normal.
    std::string why;
    auto cyl = dn::extrudeCurve(ON_ArcCurve(ON_Circle(ON_Plane(P(-10, 0, 0), ON_3dVector(1, 0, 0)), 20)), ON_3dVector(20, 0, 0), false,
                                0.001, why);
    CHECK(cyl != nullptr);
    if (!cyl) return;
    std::vector<double> ts;
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i <= 200; ++i) {
        const double th = 0.5 * ON_PI * i / 200;
        ts.push_back(th);
        pts.push_back(P(3 * std::sin(2 * th), 20 * std::cos(th), 20 * std::sin(th)));
    }
    auto rail = dn::fitCurveToSamples(ts, pts, 40, 3);
    CHECK(rail != nullptr);
    if (!rail) return;
    const ON_LineCurve profile(rail->PointAtStart(), rail->PointAtStart() + ON_3dVector(0, 3, 0));
    dn::SweepExtras ex;
    const ON_Brep& surface = *cyl;
    ex.surfaceNormal = [&surface](const ON_3dPoint& p) { return dn::surfaceNormalNear(surface, p); };
    dn::SweepResult r = dn::sweep1(*rail, {&profile}, dn::SweepFrame::AlignWithSurface, false, ON_3dVector::ZAxis, 0.001, 0.01, &ex);
    CHECK(r.brep && r.brep->IsValid());
    if (!r.brep) return;
    auto radial = [](const ON_3dPoint& p) {
        const double rr = std::hypot(p.y, p.z), th = std::atan2(p.z, p.y);
        return rr > 20 - 0.05 && rr < 23 + 0.05 && std::abs(p.x - 3 * std::sin(2 * th)) < 0.05;
    };
    CHECK(everywhere(*r.brep, radial));
    // Roadlike (z up) does not keep it along the normal.
    dn::SweepResult road = dn::sweep1(*rail, {&profile}, dn::SweepFrame::Roadlike, false, ON_3dVector::ZAxis, 0.001);
    CHECK(road.brep && !everywhere(*road.brep, radial));
}

TEST(b19_sweep_local_blending_and_point_end)
{
    ON_Arc arc(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 20.0, ON_PI / 2);
    const ON_ArcCurve rail(arc);
    // Circles across the rail at its two ends: radius 2, then 4.
    const ON_ArcCurve a(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(0, 1, 0)), 2));
    const ON_ArcCurve b(ON_Circle(ON_Plane(P(0, 20, 0), ON_3dVector(-1, 0, 0)), 4));
    dn::SweepResult global = dn::sweep1(rail, {&a, &b}, dn::SweepFrame::Freeform, false, ON_3dVector::ZAxis, 0.001);
    dn::SweepExtras ex;
    ex.localBlend = true;
    dn::SweepResult local = dn::sweep1(rail, {&a, &b}, dn::SweepFrame::Freeform, false, ON_3dVector::ZAxis, 0.001, 0.01, &ex);
    CHECK(global.brep && local.brep);
    if (!global.brep || !local.brep) return;
    // The tube's radius a quarter of the way along: 2.5 evenly, about 2.31 eased.
    const ON_3dPoint q = rail.PointAt(rail.Domain().ParameterAt(0.25));
    auto radius = [&](const ON_Brep& br) {
        double best = 1e300;
        for (int f = 0; f < br.m_F.Count(); ++f) best = std::min(best, distanceTo(*br.m_F[f].SurfaceOf(), q));
        return best;
    };
    CHECK(std::abs(radius(*global.brep) - 2.5) < 0.05);
    CHECK(std::abs(radius(*local.brep) - (2 + 2 * 0.15625)) < 0.05);

    // A point at the end: the tube closes to it (a cone on a straight rail).
    const ON_LineCurve line(P(0, 0, 0), P(0, 0, 10));
    const ON_ArcCurve c = circleAt(0, 3);
    dn::SweepExtras toPoint;
    toPoint.endPoint = P(0, 0, 10);
    dn::SweepResult cone = dn::sweep1(line, {&c}, dn::SweepFrame::Freeform, false, ON_3dVector::ZAxis, 0.001, 0.01, &toPoint);
    CHECK(cone.brep && cone.brep->IsValid());
    if (cone.brep)
        CHECK(everywhere(*cone.brep, [](const ON_3dPoint& p) { return std::abs(std::hypot(p.x, p.y) - 3 * (1 - p.z / 10)) < 0.01; }));
}

TEST(b19_sweep_command_options)
{
    Session s;
    ON_Arc arc(ON_Plane(P(0, 0, 0), ON_3dVector(0, 0, 1)), 20.0, ON_PI / 2);
    const dn::ObjectId rail = s.doc.add(ON_ArcCurve(arc));
    const dn::ObjectId prof = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(20, 0, 0), ON_3dVector(0, 1, 0)), 2)));
    s.doc.setSelection({rail});
    s.run.typed("Sweep1");
    s.doc.select(prof);
    s.run.typed("");
    s.type({"Frame"});
    CHECK(s.run.promptLine().find("RoadlikeAxis=Top") != std::string::npos);
    s.type({"RoadlikeAxis"});
    CHECK(s.run.promptLine().find("RoadlikeAxis=Front") != std::string::npos);
    s.type({"ShapeBlending", "Simplify", "RebuildPoints", "8"});
    CHECK(s.run.promptLine().find("ShapeBlending=Local") != std::string::npos);
    CHECK(s.run.promptLine().find("RebuildPoints=8") != std::string::npos);
    s.run.typed("");
    CHECK(!s.run.active());
    const ON_Brep* b = s.lastBrep();
    CHECK(b && b->IsValid());
}

// ---- Move Normal (docs/commands/move_copy.md 第 14 节) ----

TEST(b19_move_normal)
{
    Session s;
    // A sloping plane whose normal is (0, -1, 1) / sqrt 2.
    ON_Plane pl(P(0, 0, 0), ON_3dVector(0, -1, 1));
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(-10, 10), true);
    ps->SetExtents(1, ON_Interval(-10, 10), true);
    ON_Brep board;
    ON_Surface* raw = ps;
    board.Create(raw);
    const dn::ObjectId bd = s.doc.add(board);
    const dn::ObjectId l = s.doc.add(ON_LineCurve(P(0, 0, 0), P(1, 0, 0)));
    s.doc.setSelection({l});
    s.run.start("Move", "Normal");
    CHECK(s.run.prompt().faceUnderCursor);
    s.run.input(dn::Input::pickedFace(bd, 0, P(0, 0, 0)));
    CHECK(s.run.prompt().constrainTo.has_value());
    s.run.typed("4");
    CHECK(!s.run.active());
    const auto* lc = ON_LineCurve::Cast(s.doc.find(l)->geometry.get());
    const ON_3dVector n = ON_3dVector(0, -1, 1) / std::sqrt(2.0);
    CHECK(lc && lc->m_line.from.DistanceTo(ON_3dPoint::Origin + 4 * n) < 1e-9);
    // Typed as an option, and a click off a surface asks again.
    Session t;
    const dn::ObjectId l2 = t.doc.add(ON_LineCurve(P(0, 0, 0), P(1, 0, 0)));
    t.doc.setSelection({l2});
    t.type({"Move", "Normal"});
    t.run.input(dn::Input::picked(P(1, 1, 1)));
    CHECK(t.run.active() && t.said.find("surface") != std::string::npos);
}

// ---- Mirror 3Point, XAxis, YAxis (docs/commands/rotate_scale_mirror.md 第 15 节) ----

TEST(b19_mirror_three_points_and_axes)
{
    Session s;
    const dn::ObjectId l = s.doc.add(ON_LineCurve(P(2, 1, 0), P(5, 1, 0)));
    s.doc.setSelection({l});
    s.type({"Mirror", "3Point", "0,0,0", "1,0,0", "0,1,1"});
    CHECK(!s.run.active());
    CHECK(s.count() == 2);
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1);
    if (sel.size() == 1) {
        const auto* m = ON_LineCurve::Cast(s.doc.find(sel[0])->geometry.get());
        CHECK(m && m->m_line.from.DistanceTo(P(2, 0, 1)) < 1e-9 && m->m_line.to.DistanceTo(P(5, 0, 1)) < 1e-9);
    }
    // Three points in a line are refused; the command waits.
    Session t;
    t.doc.setSelection({t.doc.add(ON_LineCurve(P(2, 1, 0), P(5, 1, 0)))});
    t.run.start("Mirror", "3Point");
    t.type({"0,0,0", "1,0,0", "2,0,0"});
    CHECK(t.run.active());
    CHECK(t.said.find("line") != std::string::npos);
    // XAxis and YAxis: across the construction plane's axes at once.
    Session x;
    x.doc.setSelection({x.doc.add(ON_LineCurve(P(2, 1, 0), P(5, 1, 0)))});
    x.type({"Mirror", "XAxis"});
    CHECK(!x.run.active());
    const auto xs = x.doc.selected();
    CHECK(xs.size() == 1);
    if (xs.size() == 1) CHECK(ON_LineCurve::Cast(x.doc.find(xs[0])->geometry.get())->m_line.from.DistanceTo(P(2, -1, 0)) < 1e-9);
    Session y;
    y.doc.setSelection({y.doc.add(ON_LineCurve(P(2, 1, 0), P(5, 1, 0)))});
    y.type({"Mirror", "YAxis"});
    const auto ys = y.doc.selected();
    CHECK(ys.size() == 1);
    if (ys.size() == 1) CHECK(ON_LineCurve::Cast(y.doc.find(ys[0])->geometry.get())->m_line.from.DistanceTo(P(-2, 1, 0)) < 1e-9);
}

// ---- MoveFace on curved solids, without OCCT (docs/commands/move_face.md 第 7 节; with it: tests/occt) ----

TEST(b19_move_face_curved_says_why_without_occt)
{
    if (dn::faceOffsettingAvailable()) return;  // a build that installed OCCT's: tested in dnurbs_occt_tests
    std::string why;
    auto c = dn::extrudeCurve(circleAt(0, 5), ON_3dVector(0, 0, 10), true, 0.001, why);
    CHECK(c && c->IsSolid());
    if (!c) return;
    int top = -1;
    for (int i = 0; i < c->m_F.Count(); ++i)
        if (dn::outwardNormal(*c, i).z > 0.99) top = i;
    CHECK(top >= 0);
    dn::MoveFacesResult n = dn::moveFaces(*c, {top}, ON_3dVector(0, 0, 3), true, 0.001);
    CHECK(!n.brep && n.why.find("OCCT") != std::string::npos);
    dn::MoveFacesResult f = dn::moveFaces(*c, {top}, ON_3dVector(0, 0, 3), false, 0.001);
    CHECK(!f.brep && f.why.find("Normal") != std::string::npos);
}

// ---- PointsOn for polysurfaces (docs/commands/points_on.md 第 13 节) ----

TEST(b19_points_on_polysurface)
{
    Session s;
    std::string why;
    ON_Polyline pl;
    pl.Append(P(0, 0)), pl.Append(P(10, 0)), pl.Append(P(10, 10));
    auto wall = dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, 5), false, 0.001, why);
    CHECK(wall && wall->m_F.Count() == 2);
    if (!wall) return;
    const dn::ObjectId id = s.doc.add(*wall);
    s.doc.setSelection({id});
    s.run.typed("PointsOn");
    CHECK(s.doc.pointsOn(id));
    CHECK(s.said.find("polysurface") != std::string::npos);
    const std::vector<ON_3dPoint> pts = dn::controlPoints(*s.doc.find(id)->geometry);
    CHECK(pts.size() == 6);  // two faces of 2 x 2, the shared edge's two once
    // The shared corner moved: both faces follow, still joined.
    std::vector<ON_3dPoint> moved = pts;
    int k = -1;
    for (size_t i = 0; i < pts.size(); ++i)
        if (pts[i].DistanceTo(P(10, 0, 5)) < 1e-9) k = int(i);
    CHECK(k >= 0);
    if (k < 0) return;
    moved[size_t(k)] = P(12, -1, 6);
    auto g = dn::withControlPoints(*s.doc.find(id)->geometry, moved, 0.001);
    const auto* b = g ? ON_Brep::Cast(g.get()) : nullptr;
    CHECK(b && b->IsValid() && b->m_F.Count() == 2);
    if (!b) return;
    int shared = 0;
    for (int e = 0; e < b->m_E.Count(); ++e) shared += b->m_E[e].TrimCount() == 2 ? 1 : 0;
    CHECK(shared == 1);
    bool reaches = false;
    for (int v = 0; v < b->m_V.Count(); ++v) reaches = reaches || b->m_V[v].point.DistanceTo(P(12, -1, 6)) < 1e-6;
    CHECK(reaches);
}
