// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Trim (docs/commands/trim.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/File3dm.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(double x0, double y0, double x1, double y1)
    {
        return doc.add(ON_LineCurve(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0)));
    }
    void pick(dn::ObjectId id, double x, double y) { run.input(dn::Input::pickedCurve(id, ON_3dPoint(x, y, 0))); }
    // Trim with the given cutters (none: Enter alone, all curves).
    void trimWith(std::vector<dn::ObjectId> cutters)
    {
        doc.setSelection(cutters);
        type({"Trim"});
        if (cutters.empty()) type({""});
    }
    ON_Line lineOf(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        const auto* l = o ? ON_LineCurve::Cast(o->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
    const ON_Geometry* geo(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        return o ? o->geometry.get() : nullptr;
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool isLine(const ON_Line& l, ON_3dPoint a, ON_3dPoint b) { return near(l.from, a) && near(l.to, b); }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
}  // namespace

TEST(trim_1_cut_off_one_side)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), v = s.line(0, -10, 0, 10);
    s.trimWith({v});
    s.pick(h, 5, 0);
    CHECK(s.run.active());  // keeps going until Enter
    s.type({""});
    CHECK(!s.run.active());
    CHECK(isLine(s.lineOf(h), P(-10, 0), P(0, 0)));
    CHECK(isLine(s.lineOf(v), P(0, -10), P(0, 10)));
    CHECK(s.doc.selected().empty());
}

TEST(trim_2_cut_out_the_middle)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), a = s.line(-5, -5, -5, 5), b = s.line(5, -5, 5, 5);
    s.trimWith({a, b});
    s.pick(h, 0, 0);
    s.type({""});
    CHECK(s.doc.objects().size() == 4);
    CHECK(isLine(s.lineOf(h), P(-10, 0), P(-5, 0)));
    CHECK(isLine(s.lineOf(s.doc.objects().back().id), P(5, 0), P(10, 0)));
}

TEST(trim_3_circle_becomes_an_arc)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    const auto h = s.line(-10, 0, 10, 0);
    s.trimWith({h});
    s.pick(c, 0, 5);  // the upper half goes
    s.type({""});
    const auto* arc = ON_ArcCurve::Cast(s.geo(c));
    CHECK(arc && !arc->IsCircle() && std::abs(arc->m_arc.AngleDegrees() - 180) < 1e-9);
    CHECK(arc && std::abs(arc->m_arc.Radius() - 5) < 1e-12);
    CHECK(arc && arc->PointAt(arc->Domain().Mid()).y < 0);
    const bool ends = arc && ((near(arc->PointAtStart(), P(-5, 0)) && near(arc->PointAtEnd(), P(5, 0))) ||
                              (near(arc->PointAtStart(), P(5, 0)) && near(arc->PointAtEnd(), P(-5, 0))));
    CHECK(ends);
    // Across the seam: the circle starts at (5,0); cutting the right half keeps one arc on the left.
    Session t;
    t.type({"Circle", "0,0", "5"});
    const auto c2 = t.doc.objects().back().id;
    const auto v = t.line(0, -10, 0, 10);
    t.trimWith({v});
    t.pick(c2, 5, 0);
    t.type({""});
    const auto* left = ON_ArcCurve::Cast(t.geo(c2));
    CHECK(left && std::abs(left->m_arc.AngleDegrees() - 180) < 1e-9 && left->PointAt(left->Domain().Mid()).x < 0);
}

TEST(trim_4_closed_curve_with_one_hit_is_refused)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    const auto t = s.line(-10, 5, 10, 5);  // tangent at the top
    s.trimWith({t});
    s.pick(c, 0, -5);
    CHECK(s.run.active() && ON_ArcCurve::Cast(s.geo(c))->IsCircle());
    s.type({""});
}

TEST(trim_5_rectangle)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6"});
    const auto r = s.doc.objects().back().id;
    const auto v = s.line(5, -2, 5, 8);
    s.trimWith({v});
    s.pick(r, 10, 3);  // the right half goes
    s.type({""});
    const auto* pl = ON_PolylineCurve::Cast(s.geo(r));
    CHECK(pl && !pl->IsClosed() && pl->m_pline.Count() == 4);
    CHECK(pl && near(pl->m_pline[0], P(5, 6)) && near(pl->m_pline[1], P(0, 6)) && near(pl->m_pline[2], P(0, 0)) &&
          near(pl->m_pline[3], P(5, 0)));
}

TEST(trim_6_rounded_rectangle)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "1"});
    const auto r = s.doc.objects().back().id;
    const auto v = s.line(5, -2, 5, 8);
    s.trimWith({v});
    s.pick(r, 10, 3);
    s.type({""});
    const auto* pc = ON_PolyCurve::Cast(s.geo(r));
    CHECK(pc && !pc->IsClosed() && pc->IsValid());
    int arcs = 0;
    for (int i = 0; pc && i < pc->Count(); ++i)
        if (const auto* a = ON_ArcCurve::Cast(pc->SegmentCurve(i))) {
            ++arcs;
            CHECK(std::abs(a->m_arc.Radius() - 1) < 1e-12 && a->m_arc.Center().x < 5);
        }
    CHECK(arcs == 2);
    CHECK(pc && near(pc->PointAtStart(), P(5, 6)) && near(pc->PointAtEnd(), P(5, 0)));
}

TEST(trim_7_cutters_trim_each_other)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), v = s.line(0, -10, 0, 10);
    s.trimWith({h, v});
    s.pick(h, 5, 0);
    s.pick(v, 0, -5);
    s.type({""});
    CHECK(isLine(s.lineOf(h), P(-10, 0), P(0, 0)));
    CHECK(isLine(s.lineOf(v), P(0, 0), P(0, 10)));
}

TEST(trim_8_enter_alone_uses_all_curves)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0);
    s.line(0, -10, 0, 10);
    s.trimWith({});
    CHECK(s.run.prompt().pickCurve);
    s.pick(h, -5, 0);
    s.type({""});
    CHECK(isLine(s.lineOf(h), P(0, 0), P(10, 0)));
}

TEST(trim_9_undo_inside_the_command)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), a = s.line(-5, -5, -5, 5), b = s.line(5, -5, 5, 5);
    s.trimWith({a, b});
    s.pick(h, 8, 0);
    s.pick(h, -8, 0);
    CHECK(isLine(s.lineOf(h), P(-5, 0), P(5, 0)));
    s.type({"Undo"});
    CHECK(isLine(s.lineOf(h), P(-10, 0), P(5, 0)));
    s.type({""});
    CHECK(s.doc.objects().size() == 3);
}

TEST(trim_10_one_undo_for_the_command)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), a = s.line(-5, -5, -5, 5), b = s.line(5, -5, 5, 5);
    s.trimWith({a, b});
    s.pick(h, 0, 0);
    s.pick(a, -5, 3);
    s.type({"", "Undo"});
    CHECK(s.doc.objects().size() == 3);
    CHECK(isLine(s.lineOf(h), P(-10, 0), P(10, 0)) && isLine(s.lineOf(a), P(-5, -5), P(-5, 5)));
    // Esc also ends and keeps the trims.
    s.trimWith({a, b});
    s.pick(h, 8, 0);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && isLine(s.lineOf(h), P(-10, 0), P(5, 0)));
}

TEST(trim_11_refused_picks)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), far = s.line(20, 20, 30, 20);
    s.trimWith({h});
    s.run.input(dn::Input::pickedCurve(0, ON_3dPoint::UnsetPoint));  // empty space
    CHECK(s.run.active());
    s.pick(far, 25, 20);  // does not cross
    CHECK(s.run.active() && isLine(s.lineOf(far), P(20, 20), P(30, 20)));
    s.type({""});
}

TEST(trim_12_saved_and_reopened)
{
    Session s;
    s.type({"Circle", "0,0", "5", "Rectangle", "Rounded", "10,0", "20,6", "1"});
    const auto c = s.doc.objects()[0].id, r = s.doc.objects()[1].id;
    const auto h = s.line(-10, 0, 10, 0), v = s.line(15, -2, 15, 8);
    s.trimWith({h, v});
    s.pick(c, 0, 5);
    s.pick(r, 20, 3);
    s.type({""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_trim.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 4);
    for (const auto& o : back.objects()) CHECK(o.geometry->IsValid());
    std::filesystem::remove(path);
}

namespace {
// What a viewport passes for a box dragged in Top over [x0, x1] x [y0, y1]: every curve's points (dense),
// those inside marked, for the curves the box reaches.
dn::Input boxIn(const dn::Document& doc, double x0, double y0, double x1, double y1, bool crossing)
{
    std::vector<dn::BoxSample> out;
    for (const dn::Object& o : doc.objects()) {
        const auto* c = ON_Curve::Cast(o.geometry.get());
        if (!c) continue;
        std::vector<dn::BoxSample> mine;
        bool reached = false;
        for (int i = 0; i <= 400; ++i) {
            const ON_3dPoint p = c->PointAt(c->Domain().ParameterAt(i / 400.0));
            const bool in = p.x >= x0 && p.x <= x1 && p.y >= y0 && p.y <= y1;
            reached = reached || in;
            mine.push_back({o.id, p, in});
        }
        if (reached) out.insert(out.end(), mine.begin(), mine.end());
    }
    return dn::Input::box(out, crossing);
}
}  // namespace

TEST(trim_box_crossing_and_window)
{
    // User report: a box dragged right to left should trim every part it touches.
    {
        Session s;
        const auto a = s.line(0, 0, 10, 0), b = s.line(0, 2, 10, 2), cut = s.line(5, -1, 5, 3);
        s.trimWith({cut});
        s.run.input(boxIn(s.doc, 6, -0.5, 8, 2.5, true));  // crossing: touches the right part of both
        CHECK(s.run.active());
        CHECK(s.lineOf(a).to.DistanceTo(ON_3dPoint(5, 0, 0)) < 1e-9 && s.lineOf(b).to.DistanceTo(ON_3dPoint(5, 2, 0)) < 1e-9);
        // Undo inside the command puts both back at once.
        s.type({"Undo"});
        CHECK(s.lineOf(a).to.DistanceTo(ON_3dPoint(10, 0, 0)) < 1e-9 && s.lineOf(b).to.DistanceTo(ON_3dPoint(10, 2, 0)) < 1e-9);
        // Window: only parts wholly inside (the right part of the lower line; the cutter is not cut).
        s.run.input(boxIn(s.doc, 4, -0.5, 11, 0.5, false));
        CHECK(s.lineOf(a).to.DistanceTo(ON_3dPoint(5, 0, 0)) < 1e-9 && s.lineOf(b).to.DistanceTo(ON_3dPoint(10, 2, 0)) < 1e-9);
        CHECK(s.lineOf(cut).from.DistanceTo(ON_3dPoint(5, -1, 0)) < 1e-9 && s.lineOf(cut).to.DistanceTo(ON_3dPoint(5, 3, 0)) < 1e-9);
        s.run.input(dn::Input::enter());
        CHECK(!s.run.active() && s.doc.objects().size() == 3);
    }
    {
        // A circle cut by a line through it; a crossing box over its top takes the upper half away.
        Session s;
        const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_3dPoint(0, 0, 0), 5)));
        const auto cut = s.line(-10, 0, 10, 0);
        s.trimWith({cut});
        s.run.input(boxIn(s.doc, -1, 4, 1, 6, true));
        const auto* g = ON_Curve::Cast(s.geo(c));
        const double len = g ? dn::arcLength(*g, g->Domain().Min(), g->Domain().Max()) : 0;
        CHECK(g && std::abs(len - 5 * ON_PI) < 1e-6 && g->PointAt(g->Domain().Mid()).y < 0);
        // The middle of a line, crossed by two cutters, inside a crossing box: two pieces remain.
        Session t;
        const auto l = t.line(0, 0, 10, 0), c1 = t.line(3, -1, 3, 1), c2 = t.line(7, -1, 7, 1);
        t.trimWith({c1, c2});
        t.run.input(boxIn(t.doc, 4, -0.5, 6, 0.5, true));
        CHECK(t.doc.objects().size() == 4 && t.lineOf(l).to.DistanceTo(ON_3dPoint(3, 0, 0)) < 1e-9);
    }
}

// Markup 20261111-232957: a ball cut by a plane, the part above clicked, and the part below went every time. The
// piece clicked is found by its display mesh nearest the click; the lower piece's mesh had a triangle with no area at
// the ball's pole, measured (through a 0/0) as 0 away from everything.
TEST(trim_ball_part_clicked_goes)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint(0, 0, 0), 10)));
    const auto b = doc.add(*ball);
    auto* ps = new ON_PlaneSurface(ON_Plane(ON_3dPoint(0, 0, 5), ON_3dVector::ZAxis));
    ps->SetExtents(0, ON_Interval(-20, 20), true);
    ps->SetExtents(1, ON_Interval(-20, 20), true);
    ON_Brep sheet;
    ON_Surface* s = ps;
    sheet.Create(s);
    const auto cutter = doc.add(sheet);
    for (double z : {8.0, -8.0}) {
        doc.setSelection({cutter});
        run.typed("Trim");  // the cutter selected first: straight to the part to trim away
        run.input(dn::Input::pickedFace(b, 0, ON_3dPoint(0, std::sqrt(100 - z * z), z)));
        run.typed("");
        double lo = 1e9, hi = -1e9;  // from the display mesh: a trimmed ball's own box is still the whole ball's
        for (const auto& v : dn::meshBrep(*ON_Brep::Cast(doc.find(b)->geometry.get())).vertices) lo = std::min(lo, v.z), hi = std::max(hi, v.z);
        ON_BoundingBox bb(ON_3dPoint(0, 0, lo), ON_3dPoint(0, 0, hi));
        // Clicked above: what is left reaches down to the bottom; clicked below: up to the top.
        CHECK(z > 0 ? (bb.m_min.z < -9.9 && bb.m_max.z < 5.1) : (bb.m_max.z > 9.9 && bb.m_min.z > 4.9));
        run.typed("Undo");
    }
}
