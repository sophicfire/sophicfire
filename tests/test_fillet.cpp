// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Fillet (docs/commands/fillet.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/commands/FilletCommand.h"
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
    // Fillet with a radius: pick a at (ax,ay), then b at (bx,by).
    void fillet(const char* radius, dn::ObjectId a, double ax, double ay, dn::ObjectId b, double bx, double by)
    {
        type({"Fillet", radius});
        pick(a, ax, ay);
        pick(b, bx, by);
    }
    ON_Line lineOf(dn::ObjectId id) const
    {
        const dn::Object* o = doc.find(id);
        const auto* l = o ? ON_LineCurve::Cast(o->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
    const ON_ArcCurve* arc() const
    {
        for (const auto& o : doc.objects())
            if (const auto* a = ON_ArcCurve::Cast(o.geometry.get())) return a;
        return nullptr;
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool same(const ON_3dVector& a, const ON_3dVector& b) { return (a - b).Length() <= 1e-9; }
ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}
}  // namespace

TEST(fillet_1_two_lines_meeting)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.fillet("2", a, 5, 0, b, 0, 5);
    CHECK(!s.run.active());
    CHECK(near(s.lineOf(a).from, ON_3dPoint(2, 0, 0)) && near(s.lineOf(a).to, ON_3dPoint(10, 0, 0)));
    CHECK(near(s.lineOf(b).from, ON_3dPoint(0, 2, 0)) && near(s.lineOf(b).to, ON_3dPoint(0, 10, 0)));
    const auto* arc = s.arc();
    CHECK(arc && near(arc->m_arc.Center(), ON_3dPoint(2, 2, 0)) && std::abs(arc->m_arc.Radius() - 2) < 1e-9);
    // Tangent at both ends: the arc meets each line along it.
    CHECK(arc && near(arc->PointAtStart(), ON_3dPoint(2, 0, 0)) && near(arc->PointAtEnd(), ON_3dPoint(0, 2, 0)));
    CHECK(arc && same(unit(arc->TangentAt(arc->Domain()[0])), ON_3dVector(-1, 0, 0)));
    CHECK(arc && same(unit(arc->TangentAt(arc->Domain()[1])), ON_3dVector(0, 1, 0)));
    CHECK(s.doc.selected().empty());
}

TEST(fillet_2_lines_are_extended)
{
    Session s;
    const auto a = s.line(0, 0, 5, 0), b = s.line(8, 3, 8, 10);
    s.fillet("1", a, 2, 0, b, 8, 6);
    CHECK(near(s.lineOf(a).from, ON_3dPoint(0, 0, 0)) && near(s.lineOf(a).to, ON_3dPoint(7, 0, 0)));
    CHECK(near(s.lineOf(b).from, ON_3dPoint(8, 1, 0)) && near(s.lineOf(b).to, ON_3dPoint(8, 10, 0)));
    CHECK(s.arc() && near(s.arc()->m_arc.Center(), ON_3dPoint(7, 1, 0)));
}

TEST(fillet_3_crossing_lines_keep_the_picked_side)
{
    Session s;
    const auto a = s.line(-10, 0, 10, 0), b = s.line(0, -10, 0, 10);
    s.fillet("0", a, -5, 0, b, 0, 5);  // keep the left part of a and the upper part of b
    CHECK(near(s.lineOf(a).from, ON_3dPoint(-10, 0, 0)) && near(s.lineOf(a).to, ON_3dPoint(0, 0, 0)));
    CHECK(near(s.lineOf(b).from, ON_3dPoint(0, 0, 0)) && near(s.lineOf(b).to, ON_3dPoint(0, 10, 0)));
    Session t;
    const auto c = t.line(-10, 0, 10, 0), d = t.line(0, -10, 0, 10);
    t.fillet("0", c, 5, 0, d, 0, -5);  // the other corner
    CHECK(near(t.lineOf(c).from, ON_3dPoint(0, 0, 0)) && near(t.lineOf(c).to, ON_3dPoint(10, 0, 0)));
    CHECK(near(t.lineOf(d).from, ON_3dPoint(0, -10, 0)) && near(t.lineOf(d).to, ON_3dPoint(0, 0, 0)));
}

TEST(fillet_4_radius_zero_makes_a_corner)
{
    Session s;
    const auto a = s.line(0, 0, 5, 0), b = s.line(8, 3, 8, 10);
    s.fillet("0", a, 2, 0, b, 8, 6);
    CHECK(near(s.lineOf(a).to, ON_3dPoint(8, 0, 0)) && near(s.lineOf(b).from, ON_3dPoint(8, 0, 0)));
    CHECK(!s.arc() && s.doc.objects().size() == 2);
}

TEST(fillet_5_join)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Fillet", "2", "Join"});
    s.pick(a, 5, 0);
    s.pick(b, 0, 5);
    CHECK(s.doc.objects().size() == 1);
    const auto* pc = ON_PolyCurve::Cast(s.doc.objects()[0].geometry.get());
    CHECK(pc && pc->Count() == 3 && ON_ArcCurve::Cast(pc->SegmentCurve(1)));
}

TEST(fillet_6_no_trim)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Fillet", "2", "Trim"});
    s.pick(a, 5, 0);
    s.pick(b, 0, 5);
    CHECK(s.doc.objects().size() == 3 && s.arc());
    CHECK(near(s.lineOf(a).from, ON_3dPoint(0, 0, 0)) && near(s.lineOf(b).from, ON_3dPoint(0, 0, 0)));
}

TEST(fillet_7_rectangle_corner)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId id = s.doc.objects()[0].id;
    s.fillet("1", id, 5, 0, id, 10, 2.5);  // bottom edge, right edge
    const auto* pc = ON_PolyCurve::Cast(s.doc.find(id)->geometry.get());
    CHECK(pc && pc->Count() == 5 && pc->IsClosed() && pc->IsValid());
    const auto* arc = pc ? ON_ArcCurve::Cast(pc->SegmentCurve(1)) : nullptr;
    CHECK(arc && near(arc->m_arc.Center(), ON_3dPoint(9, 1, 0)) && std::abs(arc->m_arc.Radius() - 1) < 1e-9);
    // The corner where the polyline starts and ends (left edge with bottom edge).
    Session t;
    t.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId r = t.doc.objects()[0].id;
    t.fillet("1", r, 5, 0, r, 0, 2.5);
    const auto* pd = ON_PolyCurve::Cast(t.doc.find(r)->geometry.get());
    CHECK(pd && pd->Count() == 5 && pd->IsClosed());
    bool found = false;
    for (int i = 0; pd && i < pd->Count(); ++i)
        if (const auto* a = ON_ArcCurve::Cast(pd->SegmentCurve(i))) found = near(a->m_arc.Center(), ON_3dPoint(1, 1, 0));
    CHECK(found);
}

TEST(fillet_8_polyline_end_and_a_line)
{
    Session s;
    s.type({"Polyline", "0,10", "0,0", "5,0", ""});
    const dn::ObjectId pl = s.doc.objects()[0].id;
    const auto b = s.line(8, 3, 8, 10);
    s.fillet("1", pl, 3, 0, b, 8, 6);
    const auto* p = ON_PolylineCurve::Cast(s.doc.find(pl)->geometry.get());
    CHECK(p && p->m_pline.Count() == 3);
    CHECK(p && near(p->m_pline[0], ON_3dPoint(0, 10, 0)) && near(p->m_pline[1], ON_3dPoint(0, 0, 0)));
    CHECK(p && near(p->m_pline[2], ON_3dPoint(7, 0, 0)));  // extended to the tangent point
    CHECK(s.arc() && near(s.arc()->m_arc.Center(), ON_3dPoint(7, 1, 0)));
}

TEST(fillet_9_refused)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 5, 10, 5);  // parallel
    s.fillet("1", a, 5, 0, b, 5, 5);
    CHECK(s.run.active() && s.doc.objects().size() == 2);
    Session t;
    const auto c = t.line(0, 0, 10, 0), d = t.line(0, 0, 0, 3);
    t.fillet("5", c, 5, 0, d, 0, 2);  // too large for the short line
    CHECK(t.run.active() && !t.arc() && near(t.lineOf(d).to, ON_3dPoint(0, 3, 0)));
    Session u;
    u.type({"Circle", "0,0", "5", "Fillet"});
    u.pick(u.doc.objects()[0].id, 5, 0);
    // A closed curve is taken now (docs/commands/draw_partials_finish.md): the second curve is asked for.
    CHECK(u.run.active() && u.run.prompt().text == "Select second curve to fillet");
    Session v;
    v.type({"Fillet"});
    v.run.input(dn::Input::pickedCurve(0, ON_3dPoint::UnsetPoint));  // empty space
    CHECK(v.run.active());
}

TEST(fillet_10_radius_is_remembered)
{
    Session s;
    s.type({"Fillet", "Radius", "3.5"});
    s.run.input(dn::Input::escape());
    s.type({"Fillet"});
    CHECK(s.run.prompt().options[0].name == "Radius" && s.run.prompt().options[0].value == "3.5");
    s.run.input(dn::Input::escape());
}

TEST(fillet_11_escape_and_undo)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Fillet", "2"});
    s.pick(a, 5, 0);
    CHECK(s.doc.isSelected(a));  // the first curve is highlighted
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 2 && s.doc.selected().empty());
    s.fillet("2", a, 5, 0, b, 0, 5);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2 && near(s.lineOf(a).from, ON_3dPoint(0, 0, 0)));
}

TEST(fillet_12_saved_and_reopened)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    const dn::ObjectId id = s.doc.objects()[0].id;
    s.fillet("1", id, 5, 0, id, 10, 2.5);
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_fillet.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* pc = back.objects().size() == 1 ? ON_PolyCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    CHECK(pc && pc->IsValid() && pc->IsClosed() && pc->Count() == 5);
    std::filesystem::remove(path);
}

TEST(fillet_13_picking_a_curve_gives_the_point_on_it)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0);
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
    CHECK(dn::pickNearest(s.doc, top, ON_2dPoint(140, 103), 6) == a);
    const ON_3dPoint at = dn::nearestDisplayPoint(*s.doc.find(a)->geometry, top, ON_2dPoint(140, 103));
    CHECK(near(at, ON_3dPoint(4, 0, 0)));
    s.type({"Fillet"});
    CHECK(s.run.prompt().pickCurve && !s.run.prompt().selectObjects);
    s.run.input(dn::Input::escape());
}
