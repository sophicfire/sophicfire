// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Arc (docs/commands/arc.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/ArcMath.h"
#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_ArcCurve* arc() const
    {
        return doc.objects().empty() ? nullptr : ON_ArcCurve::Cast(doc.objects().back().geometry.get());
    }
};
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool isArc(const ON_ArcCurve* c, const ON_3dPoint& center, double r, const ON_3dPoint& from, const ON_3dPoint& to,
           double sweepDeg)
{
    return c && !c->IsClosed() && near(c->m_arc.Center(), center) && std::abs(c->m_arc.Radius() - r) <= 1e-9 &&
           near(c->PointAtStart(), from) && near(c->PointAtEnd(), to) &&
           std::abs(c->m_arc.AngleDegrees() - sweepDeg) <= 1e-9;
}
}  // namespace

TEST(arc_1_center_start_angle)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});
    CHECK(!s.run.active());
    CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(0, 5, 0), 90));
}

TEST(arc_2_negative_angle_is_clockwise)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "-90"});
    CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(0, -5, 0), 90));
}

TEST(arc_3_sweep_follows_the_cursor)
{
    Session s;
    s.type({"Arc", "0,0", "5,0"});
    // The cursor goes round the top half, past 180 degrees, to the bottom.
    for (double deg : {20.0, 60.0, 100.0, 140.0, 180.0, 220.0, 270.0}) {
        const double a = deg * ON_PI / 180;
        const auto pv = s.run.preview(ON_3dPoint(5 * std::cos(a), 5 * std::sin(a), 0));
        CHECK(pv.shapes.size() == 1);
    }
    CHECK(s.run.preview(ON_3dPoint(0, -5, 0)).readout == "270.00°");
    s.run.input(dn::Input::picked(ON_3dPoint(0, -5, 0)));
    CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(0, -5, 0), 270));
    // Without that movement, the same point is the short way round.
    Session t;
    t.type({"Arc", "0,0", "5,0", "0,-5"});
    CHECK(isArc(t.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(0, -5, 0), 90));
}

TEST(arc_4_three_points)
{
    Session s;
    s.type({"Arc", "3Point", "5,0", "0,5", "-5,0"});
    CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(-5, 0, 0), 180));
    CHECK(s.arc() && std::abs(s.arc()->PointAt(s.arc()->Domain().Mid()).y - 5) < 1e-9);
}

TEST(arc_5_start_end_point)
{
    Session s;
    s.type({"Arc", "StartEnd", "5,0", "-5,0", "0,5"});
    CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(-5, 0, 0), 180));
    CHECK(s.arc() && s.arc()->PointAt(s.arc()->Domain().Mid()).y > 0);
}

TEST(arc_6_start_end_direction)
{
    Session s;
    s.type({"Arc", "StartEnd", "0,0", "10,0", "Direction", "0,10"});
    const auto* a = s.arc();
    CHECK(isArc(a, ON_3dPoint(5, 0, 0), 5, ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), 180));
    ON_3dVector t = a ? a->TangentAt(a->Domain()[0]) : ON_3dVector::ZeroVector;
    CHECK(near(ON_3dPoint(t), ON_3dPoint(0, 1, 0)));
}

TEST(arc_7_start_end_radius)
{
    Session s;
    s.type({"Arc", "StartEnd", "0,0", "10,0", "Radius", "4"});  // less than half of 10: refused
    CHECK(s.run.active() && s.run.prompt().text == "Radius");
    s.type({"5", "5,3"});
    CHECK(isArc(s.arc(), ON_3dPoint(5, 0, 0), 5, ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), 180));
    CHECK(s.arc() && s.arc()->PointAt(s.arc()->Domain().Mid()).y > 0);
    // Radius 13 bulging down: the shorter arc, center above the chord at (5, 12).
    Session t;
    t.type({"Arc", "StartEnd", "0,0", "10,0", "Radius", "13", "5,-1"});
    const auto* a = t.arc();
    CHECK(a && near(a->m_arc.Center(), ON_3dPoint(5, 12, 0)) && std::abs(a->m_arc.Radius() - 13) < 1e-9);
    CHECK(a && a->PointAt(a->Domain().Mid()).y < 0 && a->m_arc.AngleDegrees() < 180);
}

TEST(arc_8_degenerate_input_is_refused)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "0", "360"});
    CHECK(s.run.active() && s.doc.objects().empty());
    Session t;
    t.type({"Arc", "3Point", "0,0", "5,0", "10,0"});
    CHECK(t.run.active() && t.doc.objects().empty());
    Session u;
    u.type({"Arc", "0,0", "0,0"});  // start on the center
    CHECK(u.run.active() && u.run.prompt().text == "Start of arc");
    Session v;
    v.type({"Arc", "StartEnd", "0,0", "10,0", "Direction", "20,0"});
    CHECK(v.run.active() && v.doc.objects().empty());
    CHECK(!dn::arcStartEndRadius(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), 0, ON_3dPoint(5, 1, 0), ON_xy_plane, 1e-3));
}

TEST(arc_9_escape_and_undo)
{
    Session s;
    s.type({"Arc", "0,0", "5,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
    s.type({"Arc", "0,0", "5,0", "90", "Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(arc_10_end_mid_cen_snaps)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});
    dn::SnapSettings st;
    st.on = {dn::SnapKind::End, dn::SnapKind::Mid, dn::SnapKind::Cen};
    auto r = dn::findSnap(s.doc, top, screen(0, 5) + ON_2dVector(2, 1), st);
    CHECK(r.kind == dn::SnapKind::End && near(r.point, ON_3dPoint(0, 5, 0)));
    const ON_3dPoint mid(5 / std::sqrt(2.0), 5 / std::sqrt(2.0), 0);
    r = dn::findSnap(s.doc, top, top(mid) + ON_2dVector(1, 2), st);
    CHECK(r.kind == dn::SnapKind::Mid && near(r.point, mid));
    r = dn::findSnap(s.doc, top, screen(0, 0) + ON_2dVector(2, 2), st);
    CHECK(r.kind == dn::SnapKind::Cen && near(r.point, ON_3dPoint(0, 0, 0)));
}

TEST(arc_11_snaps_off_the_arc_do_not_appear)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});  // first quarter only
    dn::SnapSettings quad;
    quad.on = {dn::SnapKind::Quad};
    CHECK(!dn::findSnap(s.doc, top, screen(-5, 0), quad));
    CHECK(!dn::findSnap(s.doc, top, screen(0, -5), quad));
    // A line through the gap of the arc: the circle meets it at (-5,0), not on the arc.
    s.doc.add(ON_LineCurve(ON_3dPoint(-10, 0, 0), ON_3dPoint(-1, 0, 0)));
    dn::SnapSettings in;
    in.on = {dn::SnapKind::Int};
    CHECK(!dn::findSnap(s.doc, top, screen(-5, 0), in));
}

TEST(arc_12_picking)
{
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});
    const dn::ObjectId id = s.doc.objects().back().id;
    CHECK(dn::pickNearest(s.doc, top, screen(0, 5) + ON_2dVector(3, 0), 6) == id);
    CHECK(dn::pickNearest(s.doc, top, screen(-5, 0), 6) == 0);  // where the full circle would be
    CHECK(dn::pickNearest(s.doc, top, screen(0, 0), 6) == 0);
}

TEST(arc_13_saved_and_reopened)
{
    Session s;
    s.type({"Arc", "3Point", "1,2", "4,6", "9,2"});
    const ON_Arc before = s.arc()->m_arc;
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_arc.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* a = back.objects().empty() ? nullptr : ON_ArcCurve::Cast(back.objects()[0].geometry.get());
    CHECK(a && near(a->m_arc.Center(), before.Center()) && std::abs(a->m_arc.Radius() - before.Radius()) < 1e-12);
    CHECK(a && near(a->PointAtStart(), ON_3dPoint(1, 2, 0)) && near(a->PointAtEnd(), ON_3dPoint(9, 2, 0)));
    std::filesystem::remove(path);
}

TEST(arc_14_menu_entries_and_preview)
{
    Session s;
    s.run.start("Arc", "Start, Point, End");
    CHECK(s.run.prompt().text == "Start of arc");
    s.type({"5,0", "0,5"});
    CHECK(s.run.prompt().text == "End of arc");
    Session t;
    t.run.start("Arc", "Start, End, Radius");
    t.type({"0,0", "10,0"});
    CHECK(t.run.prompt().text == "Radius");
    Session u;
    u.run.start("Arc", "Start, End, Direction");
    u.type({"0,0", "10,0"});
    CHECK(u.run.prompt().text == "Direction at start");
    Session v;
    v.run.start("Arc", "Start, End, Point");
    v.type({"0,0", "10,0"});
    CHECK(v.run.prompt().text == "Point on arc");
    Session w;
    w.run.start("Arc", "Center, Start, Angle");
    CHECK(w.run.prompt().text == "Center of arc");
    w.type({"0,0", "5,0"});
    const auto pv = w.run.preview(ON_3dPoint(0, 3, 0));
    CHECK(pv.markers.size() == 2 && pv.guides.size() == 2 && pv.shapes.size() == 1);
    CHECK(pv.readout == "90.00°");
}

TEST(arc_toolbar_variants)
{
    // The Arc flyout's buttons start Arc with these options (docs/commands/arc.md, section 10).
    {
        Session s;
        s.run.start("Arc", "Start, End, Point on arc");
        s.type({"5,0", "-5,0", "0,5"});
        CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(-5, 0, 0), 180));
    }
    {
        Session s;  // right click: start, a point on the arc, end
        s.run.start("Arc", "Point on arc, End");
        s.type({"5,0", "0,5", "-5,0"});
        CHECK(isArc(s.arc(), ON_3dPoint(0, 0, 0), 5, ON_3dPoint(5, 0, 0), ON_3dPoint(-5, 0, 0), 180));
    }
    {
        Session s;
        s.run.start("Arc", "Start, End, Direction at start");
        s.type({"0,0", "10,0", "0,10"});
        CHECK(isArc(s.arc(), ON_3dPoint(5, 0, 0), 5, ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), 180));
    }
    {
        Session s;
        s.run.start("Arc", "Start, End, Radius");
        s.type({"0,0", "10,0", "5", "5,3"});
        CHECK(isArc(s.arc(), ON_3dPoint(5, 0, 0), 5, ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), 180));
    }
}
