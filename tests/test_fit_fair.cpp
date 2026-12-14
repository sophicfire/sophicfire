// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FitCrv and Fair (docs/commands/fit_fair.md, section 5).
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveFit.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

double apart(const ON_Curve& a, const ON_Curve& b)
{
    double worst = 0;
    for (const auto* x : {&a, &b}) {
        const ON_Curve& y = x == &a ? b : a;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint p = x->PointAt(x->Domain().ParameterAt(i / 400.0));
            worst = std::max(worst, p.DistanceTo(y.PointAt(dn::closestParameter(y, p))));
        }
    }
    return worst;
}

std::unique_ptr<ON_NurbsCurve> sine()
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < 99; ++i) pts.push_back(P(i * 0.5, 3 * std::sin(i * 0.5 / 8)));
    return dn::curveThroughPoints(pts, 3, false);
}

// A gentle cubic of 30 control points with a little wobble on each (alternating, 0.005 up and down).
std::unique_ptr<ON_NurbsCurve> wobbly(bool closed)
{
    std::vector<ON_3dPoint> v;
    const int n = 30;
    for (int i = 0; i < n; ++i) {
        const double a = closed ? 2 * ON_PI * i / n : i * 0.1;
        const double r = 0.005 * ((i * 7919) % 5 - 2) / 2.0;  // -0.005 .. 0.005, scattered
        v.push_back(closed ? P((10 + r) * std::cos(a), (10 + r) * std::sin(a)) : P(i, 0.002 * (i - 15) * (i - 15) + r));
    }
    return dn::curveFromControlPoints(v, 3, closed);
}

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
    void set(const std::string& name, const std::string& value)
    {
        for (int i = 0; i < 4; ++i) {
            for (const auto& o : run.prompt().options)
                if (o.name == name && o.value == value) return;
            run.typed(name);
        }
    }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
};

int cvs(const ON_Curve& c)
{
    ON_NurbsCurve n;
    return c.GetNurbForm(n) ? n.CVCount() : 0;
}

}  // namespace

TEST(fitcrv_1_5)
{
    const auto s = sine();
    // 1, 2: far fewer points, within the tolerance; fewer still with a looser one.
    dn::FitResult a = dn::refitToTolerance(*s, 0.001, 3, 0.001);
    CHECK(a.curve && a.before == 101 && a.after < 20 && apart(*a.curve, *s) <= 0.0011);
    dn::FitResult b = dn::refitToTolerance(*s, 0.1, 3, 0.001);
    CHECK(b.curve && b.after < a.after && apart(*b.curve, *s) <= 0.11);
    CHECK(a.curve && a.curve->PointAtStart().DistanceTo(s->PointAtStart()) < 1e-9 && a.curve->PointAtEnd().DistanceTo(s->PointAtEnd()) < 1e-9);
    // 3: a corner stays.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(-10, 0), P(0, 0)));
    auto up = sine();
    ON_Xform turn;
    turn.Rotation(ON_PI / 2, ON_3dVector::ZAxis, ON_3dPoint::Origin);
    up->Transform(turn);
    up->Translate(ON_3dPoint::Origin - up->PointAtStart());
    pc.Append(up.release());
    dn::FitResult c = dn::refitToTolerance(pc, 0.001, 3, 0.001);
    CHECK(c.curve != nullptr);
    if (c.curve) {
        // Within the tolerance of the pieces, and passing exactly through the corner, turning there.
        double worst = 0;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint q = c.curve->PointAt(c.curve->Domain().ParameterAt(i / 400.0));
            double best = 1e9;
            for (int k = 0; k < pc.Count(); ++k) {
                const ON_Curve* seg = pc.SegmentCurve(k);
                best = std::min(best, q.DistanceTo(seg->PointAt(dn::closestParameter(*seg, q))));
            }
            worst = std::max(worst, best);
        }
        CHECK(worst <= 0.0011);
        const double tc = dn::closestParameter(*c.curve, P(0, 0));
        CHECK(c.curve->PointAt(tc).DistanceTo(P(0, 0)) < 1e-9);
        CHECK(c.curve->TangentAt(tc - 1e-6) * c.curve->TangentAt(tc + 1e-6) < 0.5);
    }
    // 4: degree 5.
    dn::FitResult d = dn::refitToTolerance(*s, 0.001, 5, 0.001);
    ON_NurbsCurve dn5;
    CHECK(d.curve && d.curve->GetNurbForm(dn5) && dn5.Degree() == 5);
    // 5: a line and a circle are left.
    CHECK(!dn::refitToTolerance(ON_LineCurve(P(0, 0), P(5, 0)), 0.001, 3, 0.001).curve);
    CHECK(!dn::refitToTolerance(ON_ArcCurve(ON_Circle(P(0, 0), 5)), 0.001, 3, 0.001).curve);
}

TEST(fair_6_9)
{
    // 6: the wobble smoothed: far fewer turns of the curvature, within 0.01, the ends and their directions kept.
    const auto w = wobbly(false);
    dn::FairResult r = dn::fairCurve(*w, 0.01, 1, 0.001);
    CHECK(r.curve && r.flipsBefore >= 4 && r.flipsAfter < r.flipsBefore / 2);
    CHECK(r.curve && apart(*r.curve, *w) <= 0.0101 && r.moved <= 0.0101);
    if (r.curve) {
        CHECK(r.curve->PointAtStart().DistanceTo(w->PointAtStart()) < 1e-9 && r.curve->PointAtEnd().DistanceTo(w->PointAtEnd()) < 1e-9);
        CHECK((r.curve->TangentAt(r.curve->Domain().Min()) - w->TangentAt(w->Domain().Min())).Length() < 1e-9);
        CHECK((r.curve->TangentAt(r.curve->Domain().Max()) - w->TangentAt(w->Domain().Max())).Length() < 1e-9);
        ON_NurbsCurve n;
        CHECK(r.curve->GetNurbForm(n) && n.CVCount() == 30);
    }
    // 7: already smooth (control points on a parabola: no third differences): hardly moves.
    std::vector<ON_3dPoint> par;
    for (int i = 0; i < 12; ++i) par.push_back(P(i, 0.1 * i * i));
    const auto smooth = dn::curveFromControlPoints(par, 3, false);
    dn::FairResult s = dn::fairCurve(*smooth, 0.01, 1, 0.001);
    CHECK(s.curve && s.moved < 0.001);
    // 8: closed: still closed, smoother.
    const auto ring = wobbly(true);
    dn::FairResult c = dn::fairCurve(*ring, 0.01, 1, 0.001);
    CHECK(c.curve && c.curve->IsClosed() && apart(*c.curve, *ring) <= 0.0101 && c.flipsAfter <= c.flipsBefore);
    // 9: too few control points.
    const auto few = dn::curveFromControlPoints({P(0, 0), P(1, 1), P(2, 0), P(3, 1)}, 3, false);
    dn::FairResult f = dn::fairCurve(*few, 0.01, 1, 0.001);
    CHECK(!f.curve && f.why.find("too few") != std::string::npos);
}

TEST(fit_fair_10_commands)
{
    Session s;
    const auto id = s.doc.add(*sine());
    // FitCrv with DeleteInput=No: the original stays, a lighter one added.
    s.doc.setSelection({id});
    s.type({"FitCrv"});
    CHECK(s.said.find("101 control points ->") != std::string::npos);
    s.set("DeleteInput", "No");
    s.type({""});
    CHECK(s.doc.objects().size() == 2 && cvs(*s.curve(id)) == 101 && cvs(*ON_Curve::Cast(s.doc.objects().back().geometry.get())) < 20);
    // Replacing, then undone in one step; Esc leaves it.
    s.doc.setSelection({id});
    s.type({"FitCrv"});
    s.set("DeleteInput", "Yes");
    s.type({""});
    CHECK(cvs(*s.curve(id)) < 20);
    s.type({"Undo"});
    CHECK(cvs(*s.curve(id)) == 101);
    s.doc.setSelection({id});
    s.type({"FitCrv"});
    s.run.input(dn::Input::escape());
    CHECK(cvs(*s.curve(id)) == 101);
    // Fair on the wobbly one: says how the curvature turns now.
    const auto w = s.doc.add(*wobbly(false));
    s.doc.setSelection({w});
    s.type({"Fair"});
    CHECK(s.said.find("curvature now changes direction") != std::string::npos);
    s.set("DeleteInput", "Yes");
    s.type({""});
    CHECK(dn::curvatureFlips(*s.curve(w)) < dn::curvatureFlips(*wobbly(false)));
    // A line given to Fair: left, said why.
    const auto line = s.doc.add(ON_LineCurve(P(0, 50), P(10, 50)));
    s.doc.setSelection({line});
    s.said.clear();
    s.type({"Fair"});
    CHECK(s.said.find("left") != std::string::npos);
    s.run.input(dn::Input::escape());
}
