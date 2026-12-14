// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// InterpCrv (docs/commands/interp_crv.md, section 6).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/File3dm.h"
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
    const ON_NurbsCurve* curve() const
    {
        return doc.objects().empty() ? nullptr : ON_NurbsCurve::Cast(doc.objects().back().geometry.get());
    }
};

// The distance from `p` to the curve (dense samples, then golden-section on the best stretch).
double distanceTo(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 4000;
    double best = 1e300, bt = d.Min();
    for (int i = 0; i <= n; ++i) {
        const double t = d.ParameterAt(double(i) / n);
        const double dd = c.PointAt(t).DistanceTo(p);
        if (dd < best) best = dd, bt = t;
    }
    double lo = std::max(d.Min(), bt - d.Length() / n), hi = std::min(d.Max(), bt + d.Length() / n);
    for (int it = 0; it < 200; ++it) {
        const double a = lo + 0.382 * (hi - lo), b = hi - 0.382 * (hi - lo);
        if (c.PointAt(a).DistanceTo(p) < c.PointAt(b).DistanceTo(p)) hi = b;
        else lo = a;
    }
    return std::min(best, c.PointAt(0.5 * (lo + hi)).DistanceTo(p));
}

bool through(const ON_Curve& c, std::initializer_list<ON_3dPoint> pts, double e = 1e-9)
{
    for (const auto& p : pts)
        if (distanceTo(c, p) > e) return false;
    return true;
}

// Whether the curve crosses itself (segments of a fine polyline meeting away from their neighbours).
bool crossesItself(const ON_Curve& c)
{
    std::vector<ON_2dPoint> q;
    for (int i = 0; i <= 600; ++i) {
        const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(i / 600.0));
        q.emplace_back(p.x, p.y);
    }
    auto cross = [](ON_2dVector a, ON_2dVector b) { return a.x * b.y - a.y * b.x; };
    for (size_t i = 0; i + 1 < q.size(); ++i)
        for (size_t j = i + 2; j + 1 < q.size(); ++j) {
            const ON_2dVector r = q[i + 1] - q[i], s = q[j + 1] - q[j], w = q[j] - q[i];
            const double den = cross(r, s);
            if (std::abs(den) < 1e-15) continue;
            const double t = cross(w, s) / den, u = cross(w, r) / den;
            if (t > 1e-9 && t < 1 - 1e-9 && u > 1e-9 && u < 1 - 1e-9) return true;
        }
    return false;
}

void defaults(Session& s)
{
    s.type({"InterpCrv", "Degree", "3"});
    s.run.input(dn::Input::escape());
}
}  // namespace

TEST(interpcrv_1_through_four_points)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "5,10", "10,0", "15,10", ""});
    const ON_NurbsCurve* c = s.curve();
    CHECK(!s.run.active() && c && c->Degree() == 3 && c->CVCount() == 6 && !c->IsRational());
    CHECK(c && through(*c, {P(0, 0), P(5, 10), P(10, 0), P(15, 10)}));
    CHECK(c && c->PointAtStart().DistanceTo(P(0, 0)) < 1e-12 && c->PointAtEnd().DistanceTo(P(15, 10)) < 1e-12);
}

TEST(interpcrv_2_ends_relaxed)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "5,10", "10,0", "15,10", ""});
    const ON_NurbsCurve* c = s.curve();
    for (double t : {c->Domain().Min(), c->Domain().Max()}) {
        ON_3dPoint p;
        ON_3dVector d1, d2;
        c->Ev2Der(t, p, d1, d2);
        CHECK(d2.Length() < 1e-9 * d1.Length());
    }
}

TEST(interpcrv_3_uneven_spacing_no_loop)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "1,0", "1.2,0.2", "10,5", ""});
    const ON_NurbsCurve* c = s.curve();
    CHECK(c && through(*c, {P(0, 0), P(1, 0), P(1.2, 0.2), P(10, 5)}));
    CHECK(c && !crossesItself(*c));
}

TEST(interpcrv_4_degree_one)
{
    Session s;
    s.type({"InterpCrv", "Degree", "1", "0,0", "5,10", "10,0", ""});
    const ON_NurbsCurve* c = s.curve();
    CHECK(c && c->Degree() == 1 && c->CVCount() == 3 && through(*c, {P(0, 0), P(5, 10), P(10, 0)}));
    CHECK(c && std::abs(c->PointAt(c->Domain().ParameterAt(0.25)).y - 5) < 1e-6);  // straight between
    defaults(s);
    // Other degrees refused.
    s.type({"InterpCrv", "Degree", "2"});
    CHECK(s.run.active() && s.said.find("1 or 3") != std::string::npos);
    s.run.input(dn::Input::escape());
}

TEST(interpcrv_5_two_points_straight)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "10,5", ""});
    const ON_NurbsCurve* c = s.curve();
    CHECK(c && c->IsLinear(1e-9) && through(*c, {P(0, 0), P(10, 5)}));
}

TEST(interpcrv_6_closed)
{
    for (int how = 0; how < 2; ++how) {
        Session s;
        defaults(s);
        s.type({"InterpCrv", "0,0", "10,0", "12,6", "5,10", "-2,6"});
        if (how == 0) s.type({"Close"});
        else s.type({"0,0"});  // back at the start
        const ON_NurbsCurve* c = s.curve();
        CHECK(!s.run.active() && c && c->IsClosed() && c->IsPeriodic() && c->CVCount() == 8);
        CHECK(c && through(*c, {P(0, 0), P(10, 0), P(12, 6), P(5, 10), P(-2, 6)}));
        ON_3dVector a = c->TangentAt(c->Domain().Min()), b = c->TangentAt(c->Domain().Max());
        CHECK(c && (a - b).Length() < 1e-9);
    }
}

TEST(interpcrv_7_undo_repeat_cancel)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "5,10", "9,9", "Undo", "10,0", ""});
    const ON_NurbsCurve* c = s.curve();
    CHECK(c && c->CVCount() == 5 && through(*c, {P(0, 0), P(5, 10), P(10, 0)}) && distanceTo(*c, P(9, 9)) > 0.1);
    Session t;
    t.type({"InterpCrv", "0,0", "0,0"});
    CHECK(t.run.active() && t.said.find("repeats") != std::string::npos);
    t.type({""});
    CHECK(t.doc.objects().empty());
    t.type({"InterpCrv", "0,0", "5,5"});
    t.run.input(dn::Input::escape());
    CHECK(t.doc.objects().empty());
}

TEST(interpcrv_8_degree_remembered)
{
    Session s;
    s.type({"Curve"});
    const std::string curveDegree = s.run.prompt().options[0].value;
    s.run.input(dn::Input::escape());
    s.type({"InterpCrv", "Degree", "1"});
    s.run.input(dn::Input::escape());
    s.type({"InterpCrv"});
    CHECK(s.run.prompt().options[0].name == "Degree" && s.run.prompt().options[0].value == "1");
    s.run.input(dn::Input::escape());
    // Kept apart from Curve's.
    s.type({"Curve"});
    CHECK(s.run.prompt().options[0].value == curveDegree);
    s.run.input(dn::Input::escape());
    defaults(s);
}

TEST(interpcrv_9_undo_and_file)
{
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "5,10", "10,0", "15,10", ""});
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
    s.type({"Redo"});
    CHECK(s.doc.objects().size() == 1);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_interpcrv.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* c = back.objects().size() == 1 ? ON_NurbsCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    CHECK(c && c->IsValid() && through(*c, {P(0, 0), P(5, 10), P(10, 0), P(15, 10)}));
    std::filesystem::remove(path);
}

TEST(interpcrv_10_used_by_other_commands)
{
    // Fillet with a line, Offset, and a Loft between two of them.
    Session s;
    defaults(s);
    s.type({"InterpCrv", "0,0", "5,4", "10,0", "15,4", ""});
    const auto c = s.doc.objects().back().id;
    const auto l = s.doc.add(ON_LineCurve(P(12, -5), P(12, 10)));
    s.type({"Fillet", "Radius", "0.5"});
    s.run.input(dn::Input::pickedCurve(c, P(3, 3.2)));
    s.run.input(dn::Input::pickedCurve(l, P(12, -4)));
    if (s.run.active()) s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().size() == 3);
    Session t;
    defaults(t);
    t.type({"InterpCrv", "0,0", "5,4", "10,0", ""});
    const auto a = t.doc.objects().back().id;
    t.type({"InterpCrv", "0,0,5", "5,6,5", "10,0,5", ""});
    const auto b = t.doc.objects().back().id;
    t.doc.setSelection({a, b});
    t.type({"Loft", ""});
    if (t.run.active()) t.type({""});
    bool surface = false;
    for (const auto& o : t.doc.objects()) surface = surface || ON_Brep::Cast(o.geometry.get());
    CHECK(surface);
}
