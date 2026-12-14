// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Fillet and Chamfer on arcs and free-form curves (docs/commands/fillet_chamfer_curves_2.md, section 5).
#include <algorithm>
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-6) { return a.DistanceTo(b) <= e; }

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
    dn::ObjectId line(double x0, double y0, double x1, double y1)
    {
        return doc.add(ON_LineCurve(P(x0, y0), P(x1, y1)));
    }
    // The arc of the circle round (cx, cy) of radius r from angle a0 to a1 (degrees), running that way.
    dn::ObjectId arc(double cx, double cy, double r, double a0, double a1)
    {
        return doc.add(arcCurve(cx, cy, r, a0, a1));
    }
    static ON_ArcCurve arcCurve(double cx, double cy, double r, double a0, double a1)
    {
        const double lo = std::min(a0, a1) * ON_PI / 180, hi = std::max(a0, a1) * ON_PI / 180;
        ON_ArcCurve c(ON_Arc(ON_Circle(ON_Plane(P(cx, cy), ON_3dVector::ZAxis), r), ON_Interval(lo, hi)));
        if (a0 > a1) c.Reverse();
        return c;
    }
    void pick(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedCurve(id, at)); }
    void fillet(const char* r, dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb)
    {
        type({"Fillet", "Radius", r});
        pick(a, pa);
        pick(b, pb);
        if (run.active()) run.input(dn::Input::escape());
    }
    void chamfer(const char* d1, const char* d2, dn::ObjectId a, const ON_3dPoint& pa, dn::ObjectId b, const ON_3dPoint& pb)
    {
        type({"Chamfer", "Distance1", d1, "Distance2", d2});
        pick(a, pa);
        pick(b, pb);
        if (run.active()) run.input(dn::Input::escape());
    }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    // The fillet arc: the newest object.
    const ON_ArcCurve* newestArc() const { return ON_ArcCurve::Cast(doc.objects().back().geometry.get()); }
    const ON_LineCurve* newestLine() const { return ON_LineCurve::Cast(doc.objects().back().geometry.get()); }
};

// The distance from `p` to the curve (dense samples, then the best one refined).
double distanceTo(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    double best = 1e300, bt = d.Min();
    for (int i = 0; i <= 4000; ++i) {
        const double t = d.ParameterAt(i / 4000.0);
        const double dd = c.PointAt(t).DistanceTo(p);
        if (dd < best) best = dd, bt = t;
    }
    double lo = std::max(d.Min(), bt - d.Length() / 4000), hi = std::min(d.Max(), bt + d.Length() / 4000);
    for (int it = 0; it < 100; ++it) {
        const double m1 = lo + (hi - lo) / 3, m2 = hi - (hi - lo) / 3;
        (c.PointAt(m1).DistanceTo(p) < c.PointAt(m2).DistanceTo(p) ? hi : lo) = (c.PointAt(m1).DistanceTo(p) < c.PointAt(m2).DistanceTo(p) ? m2 : m1);
    }
    return std::min(best, c.PointAt(0.5 * (lo + hi)).DistanceTo(p));
}

bool parallel(ON_3dVector a, ON_3dVector b)
{
    a.Unitize();
    b.Unitize();
    return std::abs(std::abs(a * b) - 1) < 1e-6;
}
}  // namespace

TEST(filletcrv2_1_line_and_arc)
{
    Session s;
    const auto l = s.line(-10, 0, 0, 0);
    const auto a = s.arc(5, 0, 5, 0, 180);  // the upper half, (10, 0) round to (0, 0)
    s.fillet("1", l, P(-5, 0), a, P(5, 5));
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    const ON_ArcCurve* f = s.newestArc();
    const ON_3dPoint c(5 - std::sqrt(35.0), 1, 0);
    CHECK(f && near(f->m_arc.Center(), c) && std::abs(f->m_arc.Radius() - 1) < 1e-9);
    // The trimmed arc is still an arc of the same circle; both pieces end where the fillet starts and ends.
    const auto* ta = ON_ArcCurve::Cast(s.curve(a));
    CHECK(ta && near(ta->m_arc.Center(), P(5, 0), 1e-9) && std::abs(ta->m_arc.Radius() - 5) < 1e-9);
    CHECK(f && ta && (near(ta->PointAtEnd(), f->PointAtStart()) || near(ta->PointAtEnd(), f->PointAtEnd())));
    CHECK(f && (near(s.curve(l)->PointAtEnd(), f->PointAtStart()) || near(s.curve(l)->PointAtEnd(), f->PointAtEnd())));
    CHECK(near(s.curve(l)->PointAtStart(), P(-10, 0), 1e-9));
}

TEST(filletcrv2_2_two_arcs)
{
    Session s;
    const auto a = s.arc(0, 0, 5, 0, 180), b = s.arc(6, 0, 5, 0, 180);  // crossing at (3, 4)
    s.fillet("1", a, P(5 * std::cos(150 * ON_PI / 180), 5 * std::sin(150 * ON_PI / 180)), b,
             P(6 + 5 * std::cos(30 * ON_PI / 180), 5 * std::sin(30 * ON_PI / 180)));
    const ON_ArcCurve* f = s.newestArc();
    CHECK(f && near(f->m_arc.Center(), P(3, std::sqrt(27.0))) && std::abs(f->m_arc.Radius() - 1) < 1e-9);
    CHECK(ON_ArcCurve::Cast(s.curve(a)) && ON_ArcCurve::Cast(s.curve(b)));
}

TEST(filletcrv2_3_line_and_free_form)
{
    Session s;
    const auto l = s.line(0, 0, 10, 0);
    ON_NurbsCurve nc(3, false, 4, 4);
    const ON_3dPoint cvs[4] = {P(5, -5), P(5, 0), P(6, 5), P(9, 8)};
    for (int i = 0; i < 4; ++i) nc.SetCV(i, cvs[i]);
    nc.MakeClampedUniformKnotVector();
    const auto c = s.doc.add(nc);
    s.fillet("1", l, P(1, 0), c, nc.PointAt(0.8));
    CHECK(!s.run.active() && s.doc.objects().size() == 3);
    const ON_ArcCurve* f = s.newestArc();
    CHECK(f && std::abs(f->m_arc.Center().y - 1) < 1e-9);
    // R from the original free-form curve, touching it where the trimmed curve now starts or ends.
    CHECK(f && std::abs(distanceTo(nc, f->m_arc.Center()) - 1) < 1e-6);
    const ON_Curve* tc = s.curve(c);
    const bool atStart = f && (near(tc->PointAtStart(), f->PointAtStart()) || near(tc->PointAtStart(), f->PointAtEnd()));
    CHECK(atStart);
    // Tangent there.
    if (atStart) {
        const ON_3dPoint q = tc->PointAtStart();
        CHECK(parallel(tc->TangentAt(tc->Domain().Min()), ON_CrossProduct(q - f->m_arc.Center(), ON_3dVector::ZAxis)));
    }
}

TEST(filletcrv2_4_arc_extended_round_its_circle)
{
    Session s;
    const auto l = s.line(-10, 0, 10, 0);
    const auto a = s.arc(0, 4, 5, 100, 170);  // stops short of the line
    s.fillet("1", l, P(-8, 0), a, P(5 * std::cos(135 * ON_PI / 180), 4 + 5 * std::sin(135 * ON_PI / 180)));
    const ON_ArcCurve* f = s.newestArc();
    CHECK(f && near(f->m_arc.Center(), P(-std::sqrt(27.0), 1)));
    const auto* ta = ON_ArcCurve::Cast(s.curve(a));
    CHECK(ta && near(ta->m_arc.Center(), P(0, 4), 1e-9) && std::abs(ta->m_arc.Radius() - 5) < 1e-9);
    CHECK(ta && ta->m_arc.AngleRadians() > 70 * ON_PI / 180);  // longer than it was
}

TEST(filletcrv2_5_chamfer_line_and_arc)
{
    Session s;
    const auto l = s.line(-10, 0, 0, 0);
    const auto a = s.arc(5, 0, 5, 0, 180);
    s.chamfer("2", "3", l, P(-5, 0), a, P(5, 5));
    const ON_LineCurve* c = s.newestLine();
    // 3 along the arc from (0, 0): the angle from the centre goes from 180 degrees down by 3 / 5.
    const ON_3dPoint onArc(5 + 5 * std::cos(ON_PI - 0.6), 5 * std::sin(ON_PI - 0.6), 0);
    CHECK(c && near(c->m_line.from, P(-2, 0)) && near(c->m_line.to, onArc));
}

namespace {
// A line from (0, 0) to (10, 0), then (at a corner) an arc round (15, 0) up to (15, 5).
dn::ObjectId lineThenArc(Session& s)
{
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 0), P(10, 0)));
    pc.Append(new ON_ArcCurve(Session::arcCurve(15, 0, 5, 180, 90)));
    return s.doc.add(pc);
}
}  // namespace

TEST(filletcrv2_6_corner_of_one_curve)
{
    Session s;
    const auto id = lineThenArc(s);
    s.fillet("1", id, P(5, 0), id, P(15 + 5 * std::cos(135 * ON_PI / 180), 5 * std::sin(135 * ON_PI / 180)));
    CHECK(s.doc.objects().size() == 1);
    const auto* pc = ON_PolyCurve::Cast(s.curve(id));
    CHECK(pc && pc->Count() == 3 && pc->IsValid());
    const auto* f = pc ? ON_ArcCurve::Cast(pc->SegmentCurve(1)) : nullptr;
    CHECK(f && near(f->m_arc.Center(), P(15 - std::sqrt(35.0), 1)) && std::abs(f->m_arc.Radius() - 1) < 1e-9);
    // Chamfer the same corner.
    Session t;
    const auto id2 = lineThenArc(t);
    t.chamfer("1", "1", id2, P(5, 0), id2, P(15 + 5 * std::cos(135 * ON_PI / 180), 5 * std::sin(135 * ON_PI / 180)));
    const auto* pd = ON_PolyCurve::Cast(t.curve(id2));
    CHECK(pd && pd->Count() == 3 && pd->IsValid());
    const auto* cut = pd ? ON_LineCurve::Cast(pd->SegmentCurve(1)) : nullptr;
    const ON_3dPoint onArc(15 + 5 * std::cos(ON_PI - 0.2), 5 * std::sin(ON_PI - 0.2), 0);
    CHECK(cut && near(cut->m_line.from, P(9, 0)) && near(cut->m_line.to, onArc));
}

TEST(filletcrv2_7_last_segment_and_a_line)
{
    Session s;
    const auto id = lineThenArc(s);
    const auto l = s.line(18, -10, 18, 10);
    s.fillet("1", id, P(15 + 5 * std::cos(120 * ON_PI / 180), 5 * std::sin(120 * ON_PI / 180)), l, P(18, -8));
    const ON_ArcCurve* f = s.newestArc();
    CHECK(f && std::abs(f->m_arc.Radius() - 1) < 1e-9 && std::abs(f->m_arc.Center().x - 17) < 1e-6);
    CHECK(f && std::abs(f->m_arc.Center().DistanceTo(P(15, 0)) - 4) < 1e-6);  // inside the circle, touching it
    const auto* pc = ON_PolyCurve::Cast(s.curve(id));
    const auto* first = pc ? ON_LineCurve::Cast(pc->SegmentCurve(0)) : nullptr;
    CHECK(first && near(first->m_line.from, P(0, 0), 1e-9) && near(first->m_line.to, P(10, 0), 1e-9));
}

TEST(filletcrv2_8_join_no_trim_zero)
{
    {
        Session s;
        const auto l = s.line(-10, 0, 0, 0);
        const auto a = s.arc(5, 0, 5, 0, 180);
        s.type({"Fillet", "Join", "Radius", "1"});
        s.pick(l, P(-5, 0));
        s.pick(a, P(5, 5));
        CHECK(s.doc.objects().size() == 1 && s.curve(s.doc.objects()[0].id)->IsValid());
    }
    {
        Session s;
        const auto l = s.line(-10, 0, 0, 0);
        const auto a = s.arc(5, 0, 5, 0, 180);
        s.type({"Fillet", "Trim", "Radius", "1"});
        s.pick(l, P(-5, 0));
        s.pick(a, P(5, 5));
        CHECK(s.doc.objects().size() == 3 && near(s.curve(l)->PointAtEnd(), P(0, 0), 1e-9));
    }
    {
        Session s;
        const auto l = s.line(-10, 0, 10, 0);
        const auto a = s.arc(0, 4, 5, 100, 170);
        s.fillet("0", l, P(-8, 0), a, P(5 * std::cos(135 * ON_PI / 180), 4 + 5 * std::sin(135 * ON_PI / 180)));
        CHECK(s.doc.objects().size() == 2 && near(s.curve(l)->PointAtEnd(), P(-3, 0)));
        const auto* ta = ON_ArcCurve::Cast(s.curve(a));
        CHECK(ta && (near(ta->PointAtStart(), P(-3, 0)) || near(ta->PointAtEnd(), P(-3, 0))));
    }
}

TEST(filletcrv2_9_refused)
{
    {
        Session s;
        const auto l = s.line(-10, 0, 0, 0);
        const auto a = s.arc(5, 0, 5, 0, 180);
        s.type({"Fillet", "Radius", "20"});
        s.pick(l, P(-5, 0));
        s.pick(a, P(5, 5));
        CHECK(s.run.active() && s.doc.objects().size() == 2);
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        const auto l = s.doc.add(ON_LineCurve(P(-10, 0, 3), P(0, 0, -3)));
        const auto a = s.arc(5, 0, 5, 0, 180);
        s.type({"Fillet", "Radius", "1"});
        s.pick(l, P(-5, 0, 0));
        s.pick(a, P(5, 5));
        CHECK(s.run.active() && s.said.find("not in one plane") != std::string::npos);
        s.run.input(dn::Input::escape());
    }
    {
        Session s;
        s.type({"Circle", "0,0", "5", "Fillet"});
        s.pick(s.doc.objects()[0].id, P(5, 0));
        // Closed curves are taken now (docs/commands/draw_partials_finish.md): the second curve is asked for.
        CHECK(s.run.active() && s.run.prompt().text == "Select second curve to fillet");
        s.run.input(dn::Input::escape());
    }
}

TEST(filletcrv2_10_undo_and_file)
{
    Session s;
    const auto l = s.line(-10, 0, 0, 0);
    const auto a = s.arc(5, 0, 5, 0, 180);
    s.fillet("1", l, P(-5, 0), a, P(5, 5));
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2 && near(s.curve(l)->PointAtEnd(), P(0, 0), 1e-9));
    s.type({"Redo"});
    CHECK(s.doc.objects().size() == 3);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_filletcrv2.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int valid = 0;
    for (const auto& o : back.objects()) valid += ON_Curve::Cast(o.geometry.get()) && o.geometry->IsValid();
    CHECK(valid == 3);
    std::filesystem::remove(path);
}
