// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MatchCrvDir and CrvSeam (docs/commands/crv_seam_dir.md, section 5).
#include <cmath>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/CurveSeam.h"
#include "core/CurveTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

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
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
};

// The largest distance from points along `a` to `b`.
double apart(const ON_Curve& a, const ON_Curve& b)
{
    double worst = 0;
    for (int i = 0; i <= 400; ++i) {
        const ON_3dPoint p = a.PointAt(a.Domain().ParameterAt(i / 400.0));
        worst = std::max(worst, p.DistanceTo(b.PointAt(dn::closestParameter(b, p))));
    }
    return worst;
}

bool counterClockwise(const ON_Curve& c)
{
    // Just after the start, the curve turns left of the line from its middle to its start.
    ON_BoundingBox box;
    c.GetBoundingBox(box);
    const ON_3dVector out = c.PointAtStart() - box.Center();
    return ON_CrossProduct(out, c.TangentAt(c.Domain().Min())).z > 0;
}

}  // namespace

TEST(match_crv_dir_1_3)
{
    // 1: three parallel lines, the middle one the other way; the first is the reference.
    {
        Session s;
        const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
        const auto b = s.doc.add(ON_LineCurve(P(10, 5), P(0, 5)));
        const auto c = s.doc.add(ON_LineCurve(P(0, 10), P(10, 10)));
        s.doc.setSelection({a, b, c});
        s.type({"MatchCrvDir"});
        s.pick(a, P(5, 0));
        // Turned at once; the command stays to show every curve's arrows as they now run (three curves, the reference
        // among them), until Enter.
        CHECK(s.run.active() && s.curve(b)->PointAtStart().DistanceTo(P(0, 5)) < 1e-9);
        int starts = 0;
        for (const auto& d : s.run.preview(ON_3dPoint::UnsetPoint).dots) starts += d.DistanceTo(P(0, 0)) < 1e-9 || d.DistanceTo(P(0, 5)) < 1e-9 || d.DistanceTo(P(0, 10)) < 1e-9;
        CHECK(starts == 3 && !s.run.preview(ON_3dPoint::UnsetPoint).arrows.empty());
        s.type({""});
        CHECK(!s.run.active());
        CHECK(s.curve(b)->PointAtStart().DistanceTo(P(0, 5)) < 1e-9);
        CHECK(s.curve(c)->PointAtStart().DistanceTo(P(0, 10)) < 1e-9);
        CHECK(s.said.find("1 of 2 curves reversed to match.") != std::string::npos);
        s.type({"Undo"});
        CHECK(s.curve(b)->PointAtStart().DistanceTo(P(10, 5)) < 1e-9);
    }
    // 2: two circles going round different ways.
    {
        Session s;
        ON_ArcCurve cw(ON_Circle(P(0, 0), 5));
        cw.Reverse();
        const auto ref = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10))), c = s.doc.add(cw);
        CHECK(!counterClockwise(*s.curve(c)));
        s.doc.setSelection({c});
        s.type({"MatchCrvDir"});
        s.pick(ref, P(10, 0));
        s.run.input(dn::Input::escape());  // Esc closes the result too; the turn stays
        CHECK(counterClockwise(*s.curve(c)));
    }
    // 3: the second starts where the first ends and runs on the same way: left alone (comparing the ends would say
    // its start is nearer the first one's end, and turn it).
    {
        ON_LineCurve first(P(0, 0), P(10, 0)), second(P(10, 0), P(12, 0));
        CHECK(!dn::runsAgainst(second, first, ON_3dVector::ZAxis));
        ON_LineCurve back(P(12, 0), P(10, 0));
        CHECK(dn::runsAgainst(back, first, ON_3dVector::ZAxis));
    }
}

TEST(crv_seam_4_6)
{
    // 4: a circle, clicked at (0, 10): starts there, still a circle of radius 10.
    {
        Session s;
        const auto id = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
        s.doc.setSelection({id});
        s.type({"CrvSeam"});
        s.pick(id, P(0, 10));
        s.type({""});
        const auto* a = ON_ArcCurve::Cast(s.curve(id));
        CHECK(a && a->IsCircle() && std::abs(a->m_arc.Radius() - 10) < 1e-9 && a->PointAtStart().DistanceTo(P(0, 10)) < 1e-9);
        CHECK(s.said.find("1 seam adjusted.") != std::string::npos);
    }
    // 5: a rectangle clicked halfway along an edge: starts there, that edge in two, the same shape.
    {
        Session s;
        ON_3dPointArray r;
        for (const auto& p : {P(0, 0), P(10, 0), P(10, 6), P(0, 6), P(0, 0)}) r.Append(p);
        const ON_PolylineCurve rect(r);
        const auto id = s.doc.add(rect);
        s.doc.setSelection({id});
        s.type({"CrvSeam"});
        s.pick(id, P(10, 3));
        s.type({""});
        const auto* pl = ON_PolylineCurve::Cast(s.curve(id));
        CHECK(pl && pl->PointCount() == 6 && pl->PointAtStart().DistanceTo(P(10, 3)) < 1e-9 && pl->IsClosed());
        CHECK(pl && apart(*pl, rect) < 1e-9 && apart(rect, *pl) < 1e-9);
    }
    // 6: a smooth closed (periodic) curve: starts at the point, the same shape.
    {
        const auto c = dn::curveThroughPoints({P(0, 0), P(10, 2), P(12, 10), P(3, 12), P(-3, 6)}, 3, true);
        std::string why;
        const ON_3dPoint at = c->PointAt(c->Domain().ParameterAt(0.37));
        auto moved = dn::withSeamAt(*c, at, 0.001, why);
        CHECK(moved && moved->PointAtStart().DistanceTo(at) < 1e-9 && apart(*moved, *c) < 1e-6 && apart(*c, *moved) < 1e-6);
    }
}

TEST(crv_seam_7_10)
{
    Session s;
    // 7: three circles round one centre, starting in different places and one going the other way: Automatic lines
    // them up with the first.
    ON_ArcCurve b(ON_Circle(ON_Plane(P(0, 0), ON_3dVector(0, 1, 0), ON_3dVector(-1, 0, 0)), 8));  // starts at (0, 8)
    ON_ArcCurve c(ON_Circle(ON_Plane(P(0, 0), ON_3dVector(-1, 0, 0), ON_3dVector(0, -1, 0)), 12));  // starts at (-12, 0)
    c.Reverse();
    const auto ia = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5))), ib = s.doc.add(b), ic = s.doc.add(c);
    s.doc.setSelection({ia, ib, ic});
    s.type({"CrvSeam", "Automatic", ""});
    for (auto id : {ia, ib, ic}) {
        const ON_Curve* k = s.curve(id);
        const ON_3dVector d = k->PointAtStart() - P(0, 0);
        CHECK(d.y == d.y && std::abs(d.y) < 1e-6 && d.x > 0);  // all start on +x
        CHECK(counterClockwise(*k));
    }
    // 8: FlipDirection: the clicked one turns round, its start stays.
    s.doc.setSelection({ib});
    s.type({"CrvSeam", "FlipDirection"});
    s.pick(ib, P(0, 8));
    s.type({""});
    CHECK(!counterClockwise(*s.curve(ib)) && s.curve(ib)->PointAtStart().DistanceTo(P(8, 0)) < 1e-6);
    // 9: an open curve: left out.
    const auto open = s.doc.add(ON_LineCurve(P(0, 20), P(10, 20)));
    s.doc.setSelection({open});
    s.said.clear();
    s.type({"CrvSeam"});
    CHECK(s.said.find("open curve left out") != std::string::npos && !s.run.active());
    // 10: Esc leaves it; Undo takes the last one back in one step.
    s.doc.setSelection({ia});
    s.type({"CrvSeam"});
    s.pick(ia, P(0, 5));
    s.run.input(dn::Input::escape());
    CHECK(s.curve(ia)->PointAtStart().DistanceTo(P(5, 0)) < 1e-6);
    s.type({"Undo"});
    CHECK(counterClockwise(*s.curve(ib)));
}

TEST(crv_seam_automatic_on_a_point)
{
    // A circle starting on +x, then a diamond (corners on the axes) starting at its left corner: lined up, the diamond
    // starts at its right corner, not at the point of it nearest (5, 0) scaled out.
    ON_3dPointArray d;
    for (const auto& p : {P(-16, 0), P(0, -14), P(16, 0), P(0, 14), P(-16, 0)}) d.Append(p);
    const ON_ArcCurve circle(ON_Circle(P(0, 0), 5));
    const ON_PolylineCurve diamond(d);
    auto lined = dn::seamsLinedUp({&circle, &diamond}, ON_3dVector::ZAxis, 0.001);
    CHECK(lined.size() == 2 && lined[1]->PointAtStart().DistanceTo(P(16, 0)) < 1e-6);
    CHECK(lined.size() == 2 && counterClockwise(*lined[1]));
}
