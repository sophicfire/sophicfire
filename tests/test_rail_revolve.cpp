// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RailRevolve (docs/commands/rail_revolve.md, section 5).
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/RailRevolve.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const ON_Line kAxis(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 0, 10));

double offSurface(const ON_Brep& b, const ON_3dPoint& p)
{
    const ON_Surface& s = *b.m_F[0].SurfaceOf();
    double u = 0, v = 0;
    dn::nearestOnSurface(s, p, u, v);
    return p.DistanceTo(s.PointAt(u, v));
}

ON_NurbsCurve ellipse(double a, double b)
{
    ON_NurbsCurve n;
    ON_Ellipse(ON_Plane::World_xy, a, b).GetNurbForm(n);
    return n;
}

}  // namespace

TEST(rail_revolve_1_3)
{
    const double tol = 0.001;
    const ON_LineCurve profile(P(10, 0, 0), P(6, 0, 8));
    // 1: a circular rail: the same as revolving: a cone where the distance from the axis is 10 - z / 2.
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 10));
    dn::RailRevolveResult r = dn::railRevolve(profile, circle, kAxis, false, tol);
    CHECK(r.brep && r.brep->IsValid());
    if (r.brep) {
        const ON_Surface& s = *r.brep->m_F[0].SurfaceOf();
        double worst = 0;
        for (int i = 0; i <= 30; ++i)
            for (int j = 0; j <= 10; ++j) {
                const ON_3dPoint p = s.PointAt(s.Domain(0).ParameterAt(i / 30.0), s.Domain(1).ParameterAt(j / 10.0));
                worst = std::max(worst, std::abs(std::hypot(p.x, p.y) - (10 - p.z / 2)));
            }
        CHECK(worst < 10 * tol);
    }
    // 2, 9: an ellipse rail (10 along x where the profile is, 5 along y): the bottom on the ellipse, the top at half
    // the distance on the short side, the height 8 everywhere; within the tolerance of the true profiles.
    const ON_NurbsCurve e = ellipse(10, 5);
    dn::RailRevolveResult t = dn::railRevolve(profile, e, kAxis, false, tol);
    CHECK(t.brep && t.brep->IsValid());
    if (t.brep) {
        CHECK(offSurface(*t.brep, P(0, 5, 0)) < 10 * tol && offSurface(*t.brep, P(0, 3, 8)) < 10 * tol);
        CHECK(offSurface(*t.brep, P(-10, 0, 0)) < 10 * tol && offSurface(*t.brep, P(-6, 0, 8)) < 10 * tol);
        double worst = 0;
        for (double s : {0.03, 0.11, 0.29, 0.47, 0.61, 0.83}) {
            auto sec = dn::railRevolveSection(profile, e, kAxis, false, e.Domain().ParameterAt(s));
            for (int j = 0; j <= 8; ++j) worst = std::max(worst, offSurface(*t.brep, sec->PointAt(sec->Domain().ParameterAt(j / 8.0))));
        }
        CHECK(worst < 10 * tol);
    }
    // 3: ScaleHeight, a rail twice as far on y: there the profile is twice as wide and twice as high.
    const ON_NurbsCurve tall = ellipse(10, 20);
    dn::RailRevolveResult h = dn::railRevolve(profile, tall, kAxis, true, tol);
    CHECK(h.brep && offSurface(*h.brep, P(0, 20, 0)) < 10 * tol && offSurface(*h.brep, P(0, 12, 16)) < 10 * tol);
    CHECK(h.brep && offSurface(*h.brep, P(6, 0, 8)) < 10 * tol);
}

TEST(rail_revolve_4_8)
{
    const double tol = 0.001;
    // 4: a rail going up and down (z = 1 + sin 2a): the profile moves with it, its end on the rail.
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 24; ++i) {
        const double a = 2 * ON_PI * i / 24;
        pts.push_back(P(10 * std::cos(a), 10 * std::sin(a), 1 + std::sin(2 * a)));
    }
    const auto wavy = dn::curveThroughPoints(pts, 3, true);
    const ON_LineCurve profile(P(10, 0, 1), P(6, 0, 9));
    dn::RailRevolveResult w = dn::railRevolve(profile, *wavy, kAxis, false, tol);
    CHECK(w.brep && w.brep->IsValid());
    if (w.brep) {
        double worst = 0;
        for (int i = 0; i <= 40; ++i) worst = std::max(worst, offSurface(*w.brep, wavy->PointAt(wavy->Domain().ParameterAt(i / 40.0))));
        CHECK(worst < 10 * tol);
        const ON_3dPoint railAt45 = wavy->PointAt(dn::closestParameter(*wavy, P(7.07, 7.07, 2)));
        CHECK(offSurface(*w.brep, railAt45 + ON_3dVector(-0.4 * railAt45.x, -0.4 * railAt45.y, 8)) < 10 * tol);
    }
    // 5: the profile's other end on the axis: it stays there; valid.
    const ON_LineCurve toAxis(P(10, 0, 0), P(0, 0, 8));
    dn::RailRevolveResult c = dn::railRevolve(toAxis, ellipse(10, 5), kAxis, false, tol);
    CHECK(c.brep && c.brep->IsValid() && offSurface(*c.brep, P(0, 0, 8)) < 10 * tol);
    // 6: half an ellipse: half way round only.
    ON_NurbsCurve half = ellipse(10, 5);
    half.Trim(ON_Interval(half.Domain().Min(), half.Domain().Mid()));
    const ON_LineCurve prof(P(10, 0, 0), P(6, 0, 8));
    dn::RailRevolveResult hb = dn::railRevolve(prof, half, kAxis, false, tol);
    CHECK(hb.brep && offSurface(*hb.brep, P(0, 5, 0)) < 10 * tol && offSurface(*hb.brep, P(0, -5, 0)) > 1);
    // 7: a rail through the axis: refused.
    dn::RailRevolveResult x = dn::railRevolve(prof, ON_LineCurve(P(10, 0, 0), P(-10, 0, 0)), kAxis, false, tol);
    CHECK(!x.brep && x.why.find("axis") != std::string::npos);
    // 8: the command: profile, rail, axis; Undo; Esc.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto ip = doc.add(prof), ir = doc.add(ellipse(10, 5));
    run.typed("RailRevolve");
    run.input(dn::Input::pickedCurve(ip, P(8, 0, 4)));
    run.input(dn::Input::pickedCurve(ir, P(0, 5, 0)));
    run.input(dn::Input::picked(P(0, 0, 0)));
    run.input(dn::Input::picked(P(0, 0, 10)));
    CHECK(doc.objects().size() == 3 && ON_Brep::Cast(doc.objects().back().geometry.get()));
    run.typed("Undo");
    CHECK(doc.objects().size() == 2);
    run.typed("RailRevolve");
    run.input(dn::Input::pickedCurve(ip, P(8, 0, 4)));
    run.input(dn::Input::escape());
    CHECK(doc.objects().size() == 2);
}

TEST(typed_points_in_new_commands)
{
    // The axis, the cutting line and the soft edit targets taken from typed coordinates as well as clicks.
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto ip = doc.add(ON_LineCurve(P(10, 0, 0), P(6, 0, 8))), ir = doc.add(ellipse(10, 5));
    run.typed("RailRevolve");
    run.input(dn::Input::pickedCurve(ip, P(8, 0, 4)));
    run.input(dn::Input::pickedCurve(ir, P(0, 5, 0)));
    run.typed("0,0,0");
    run.typed("0,0,10");
    CHECK(doc.objects().size() == 3 && !run.active());
    doc.setSelection({ir});
    run.typed("CutPlane");
    run.typed("-20,1");
    run.typed("20,1");
    CHECK(doc.objects().size() == 4 && !run.active());
    run.typed("SoftEditCrv");
    run.input(dn::Input::pickedCurve(ip, P(8, 0, 4)));
    run.typed("8,3,4");
    CHECK(!run.active());
    const ON_Curve* moved = ON_Curve::Cast(doc.find(ip)->geometry.get());
    CHECK(moved && moved->PointAt(dn::closestParameter(*moved, P(8, 3, 4))).DistanceTo(P(8, 3, 4)) < 1e-6);
}
