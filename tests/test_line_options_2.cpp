// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Line, Perpendicular / Tangent (docs/commands/line_options_2.md, section 5).
#include <algorithm>
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-9) { return a.DistanceTo(b) <= tol; }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> lines)
    {
        for (const char* l : lines) run.typed(l);
    }
    void pick(dn::ObjectId c, const ON_3dPoint& at) { run.input(dn::Input::pickedEdge(c, -1, at)); }
    const ON_LineCurve* last() const
    {
        return doc.objects().empty() ? nullptr : ON_LineCurve::Cast(doc.objects().back().geometry.get());
    }
};
// The angle (degrees) between a line and a curve's tangent at the curve's point nearest `at`.
double angleTo(const ON_Line& l, const ON_Curve& c, const ON_3dPoint& at)
{
    const double t = dn::closestParameter(c, at);
    ON_3dVector a = l.Direction(), b = c.TangentAt(t);
    a.Unitize();
    return std::acos(std::clamp(std::abs(a * b), 0.0, 1.0)) * 180 / ON_PI;
}
}  // namespace

TEST(line_options2_1_6_from_and_to)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    // 1: from the circle at (10,0), 5 long: out along the radius.
    s.type({"Line", "Perpendicular"});
    s.pick(circle, P(10, 0));
    s.type({"5"});
    CHECK(s.last() && near(s.last()->m_line.from, P(10, 0), 1e-9) && near(s.last()->m_line.to, P(15, 0), 1e-9));
    // 6: tangent from (10,0), 5 long: along y.
    s.type({"Line", "Tangent"});
    s.pick(circle, P(10, 0));
    s.type({"5"});
    CHECK(s.last() && std::abs(std::abs(s.last()->m_line.to.y) - 5) < 1e-9 && std::abs(s.last()->m_line.to.x - 10) < 1e-9);
    // 2: from (0,20) to a line along x: to (0,0).
    const auto axis = s.doc.add(ON_LineCurve(P(-30, 0), P(30, 0)));
    s.run.start("Line", "Perpendicular To");
    s.type({"0,20"});
    s.pick(axis, P(3, 0));
    CHECK(s.last() && near(s.last()->m_line.to, P(0, 0)));
    // 3: from (30,0) to the circle: to (10,0).
    s.run.start("Line", "Perpendicular To");
    s.type({"30,0"});
    s.pick(circle, P(0, 10));
    CHECK(s.last() && near(s.last()->m_line.to, P(10, 0), 1e-9));
}

TEST(line_options2_4_5_perpendicular_2curves)
{
    // 4: lines y = 0 and y = 5: a line 5 long, upright.
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0))), b = s.doc.add(ON_LineCurve(P(0, 5), P(20, 5)));
    s.run.start("Line", "Perpendicular to 2 Curves");
    s.pick(a, P(8, 0));
    s.pick(b, P(9, 5));
    CHECK(s.last() && std::abs(s.last()->m_line.Length() - 5) < 1e-9 && std::abs(s.last()->m_line.from.x - s.last()->m_line.to.x) < 1e-9);
    // 5: two circles apart: on the line through their centres.
    ON_ArcCurve c1(ON_Circle(P(0, 0), 3)), c2(ON_Circle(P(20, 4), 5));
    const auto i1 = s.doc.add(c1), i2 = s.doc.add(c2);
    s.run.start("Line", "Perpendicular to 2 Curves");
    s.pick(i1, P(3, 0.5));
    s.pick(i2, P(15, 3));
    const auto* l = s.last();
    CHECK(l && std::abs(angleTo(l->m_line, c1, l->m_line.from) - 90) < 1e-6 && std::abs(angleTo(l->m_line, c2, l->m_line.to) - 90) < 1e-6);
    CHECK(l && std::abs(ON_CrossProduct(l->m_line.Direction(), P(20, 4) - P(0, 0)).Length()) < 1e-6 * l->m_line.Length() * 20.4);
}

TEST(line_options2_7_11_tangent_2curves)
{
    Session s;
    // 7: equal circles side by side, picked on top: (0,5) to (20,5).
    ON_ArcCurve c1(ON_Circle(P(0, 0), 5)), c2(ON_Circle(P(20, 0), 5));
    const auto i1 = s.doc.add(c1), i2 = s.doc.add(c2);
    s.run.start("Line", "Tangent to 2 Curves");
    s.pick(i1, P(0.5, 5));
    s.pick(i2, P(19.5, 5));
    CHECK(s.last() && near(s.last()->m_line.from, P(0, 5), 1e-9) && near(s.last()->m_line.to, P(20, 5), 1e-9));
    // 8: circles of different sizes, picked underneath: the lower outer tangent, square to both radii.
    ON_ArcCurve d1(ON_Circle(P(0, 30), 3)), d2(ON_Circle(P(20, 30), 7));
    const auto j1 = s.doc.add(d1), j2 = s.doc.add(d2);
    s.run.start("Line", "Tangent to 2 Curves");
    s.pick(j1, P(0, 27));
    s.pick(j2, P(20, 23));
    const auto* l = s.last();
    CHECK(l && std::abs((l->m_line.from - P(0, 30)) * l->m_line.Direction()) < 1e-9 * l->m_line.Length());
    CHECK(l && std::abs((l->m_line.to - P(20, 30)) * l->m_line.Direction()) < 1e-9 * l->m_line.Length());
    CHECK(l && l->m_line.from.y < 30 && l->m_line.to.y < 30);
    // 9: a free-form curve and a circle: tangent at both ends (within 0.01 degree).
    ON_NurbsCurve f(3, false, 4, 5);
    f.MakeClampedUniformKnotVector(1);
    const ON_3dPoint cv[5] = {P(0, 60), P(5, 66), P(10, 58), P(15, 64), P(20, 60)};
    for (int i = 0; i < 5; ++i) f.SetCV(i, cv[i]);
    ON_ArcCurve circle(ON_Circle(P(30, 50), 4));
    const auto k1 = s.doc.add(f), k2 = s.doc.add(circle);
    s.run.start("Line", "Tangent to 2 Curves");
    s.pick(k1, f.PointAt(f.Domain().ParameterAt(0.25)));
    s.pick(k2, P(33, 53));
    l = s.last();
    CHECK(l && angleTo(l->m_line, f, l->m_line.from) < 0.01 && angleTo(l->m_line, circle, l->m_line.to) < 0.01);
    // 10: tangent to a circle, perpendicular to a line.
    ON_ArcCurve round(ON_Circle(P(0, 100), 5));
    const auto r = s.doc.add(round), wall = s.doc.add(ON_LineCurve(P(20, 90), P(20, 120)));
    s.run.start("Line", "Tangent, Perpendicular");
    s.pick(r, P(0, 105));
    s.pick(wall, P(20, 104));
    l = s.last();
    CHECK(l && angleTo(l->m_line, round, l->m_line.from) < 1e-6 && std::abs(l->m_line.to.x - 20) < 1e-9 && std::abs(l->m_line.Direction().y) < 1e-9);
    // 11: picked where nothing can be found (two lines crossing): said, nothing made.
    const size_t before = s.doc.objects().size();
    const auto x1 = s.doc.add(ON_LineCurve(P(0, 200), P(10, 210))), x2 = s.doc.add(ON_LineCurve(P(0, 210), P(10, 200)));
    s.said.clear();
    s.run.start("Line", "Tangent to 2 Curves");
    s.pick(x1, P(2, 202));
    s.pick(x2, P(8, 202));
    CHECK(has(s.said, "No line is tangent to both") && s.doc.objects().size() == before + 2);
    s.run.input(dn::Input::escape());
}
