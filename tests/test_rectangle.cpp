// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Rectangle (docs/commands/rectangle.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_Geometry* last() const { return doc.objects().empty() ? nullptr : doc.objects().back().geometry.get(); }
    std::vector<ON_3dPoint> corners() const
    {
        std::vector<ON_3dPoint> out;
        if (const auto* pl = ON_PolylineCurve::Cast(last()))
            for (int i = 0; i < pl->m_pline.Count(); ++i) out.push_back(pl->m_pline[i]);
        return out;
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool corners(const std::vector<ON_3dPoint>& got, std::initializer_list<ON_3dPoint> want)
{
    if (got.size() != want.size()) return false;
    size_t i = 0;
    for (const ON_3dPoint& w : want)
        if (!near(got[i++], w)) return false;
    return true;
}
bool rightAngles(const std::vector<ON_3dPoint>& c)
{
    if (c.size() != 5) return false;
    for (int k = 0; k < 4; ++k) {
        const ON_3dVector a = c[k + 1] - c[k], b = c[(k + 2) % 4] - c[k + 1];
        if (std::abs(a * b) > 1e-9) return false;
    }
    return true;
}
const ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(rect_1_corner_to_corner)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    CHECK(!s.run.active());
    CHECK(corners(s.corners(), {P(0, 0), P(10, 0), P(10, 5), P(0, 5), P(0, 0)}));
    CHECK(ON_PolylineCurve::Cast(s.last())->IsClosed());
}

TEST(rect_2_typed_length_and_width)
{
    Session s;
    s.type({"Rectangle", "0,0", "10"});
    CHECK(s.run.prompt().text == "Width. Press Enter to use the length");
    s.type({"5"});
    CHECK(corners(s.corners(), {P(0, 0), P(10, 0), P(10, 5), P(0, 5), P(0, 0)}));
}

TEST(rect_3_typed_sizes_follow_the_cursor_side)
{
    Session s;
    s.type({"Rectangle", "0,0"});
    s.run.preview(P(-3, -3));  // the cursor is to the lower left
    s.type({"10", "5"});
    CHECK(corners(s.corners(), {P(0, 0), P(-10, 0), P(-10, -5), P(0, -5), P(0, 0)}));
    // Counterclockwise seen from above: positive signed area.
    const auto c = s.corners();
    double area = 0;
    for (int k = 0; k < 4; ++k) area += c[k].x * c[k + 1].y - c[k + 1].x * c[k].y;
    CHECK(area > 0);
}

TEST(rect_4_center)
{
    Session s;
    s.type({"Rectangle", "Center", "0,0", "5,2"});
    CHECK(corners(s.corners(), {P(-5, -2), P(5, -2), P(5, 2), P(-5, 2), P(-5, -2)}));
    Session t;
    t.type({"Rectangle", "Center", "0,0", "10", "4"});
    CHECK(corners(t.corners(), {P(-5, -2), P(5, -2), P(5, 2), P(-5, 2), P(-5, -2)}));
}

TEST(rect_5_three_points)
{
    Session s;
    s.type({"Rectangle", "3Point", "0,0", "10,10", "-1,1"});  // (-1,1) lies sqrt(2) to the left of the edge
    const auto c = s.corners();
    CHECK(c.size() == 5 && rightAngles(c));
    CHECK(c.size() == 5 && std::abs(c[0].DistanceTo(c[1]) - std::sqrt(200.0)) < 1e-9);
    CHECK(c.size() == 5 && std::abs(c[1].DistanceTo(c[2]) - std::sqrt(2.0)) < 1e-9);
    Session t;
    t.type({"Rectangle", "3Point", "0,0", "10,10", "2"});
    const auto d = t.corners();
    CHECK(d.size() == 5 && rightAngles(d) && std::abs(d[1].DistanceTo(d[2]) - 2) < 1e-9);
}

TEST(rect_6_vertical)
{
    Session s;
    s.type({"Rectangle", "Vertical", "0,0", "10,0", "0,0,5"});
    CHECK(corners(s.corners(), {P(0, 0), P(10, 0), P(10, 0, 5), P(0, 0, 5), P(0, 0)}));
    Session t;
    t.type({"Rectangle", "Vertical", "0,0", "10,0", "5"});
    CHECK(corners(t.corners(), {P(0, 0), P(10, 0), P(10, 0, 5), P(0, 0, 5), P(0, 0)}));
}

TEST(rect_7_rounded)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6"});
    CHECK(s.run.prompt().text == "Corner radius");
    s.type({"1"});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    CHECK(pc && pc->Count() == 8 && pc->IsClosed() && pc->IsValid());
    int lines = 0, arcs = 0;
    for (int i = 0; pc && i < pc->Count(); ++i) {
        const ON_Curve* seg = pc->SegmentCurve(i);
        if (ON_LineCurve::Cast(seg)) ++lines;
        if (const auto* a = ON_ArcCurve::Cast(seg)) {
            ++arcs;
            CHECK(std::abs(a->m_arc.Radius() - 1) < 1e-9 && std::abs(a->m_arc.AngleDegrees() - 90) < 1e-9);
        }
        const ON_Curve* next = pc->SegmentCurve((i + 1) % pc->Count());
        const ON_3dVector t1 = seg->TangentAt(seg->Domain()[1]), t2 = next->TangentAt(next->Domain()[0]);
        CHECK((t1 - t2).Length() < 1e-9);  // tangent at every joint
    }
    CHECK(lines == 4 && arcs == 4);
}

TEST(rect_8_rounded_to_a_slot)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "3"});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    CHECK(pc && pc->Count() == 6 && pc->IsClosed());  // 2 lines, 4 quarter arcs = 2 half circles
    int lines = 0;
    for (int i = 0; pc && i < pc->Count(); ++i) lines += ON_LineCurve::Cast(pc->SegmentCurve(i)) ? 1 : 0;
    CHECK(lines == 2);
}

TEST(rect_9_refused_inputs)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "4"});  // more than half of 6
    CHECK(s.run.active() && s.doc.objects().empty());
    Session t;
    t.type({"Rectangle", "0,0", "10,0"});  // no width
    CHECK(t.run.active() && t.doc.objects().empty());
    Session u;
    u.type({"Rectangle", "0,0", "0"});
    CHECK(u.run.active() && u.run.prompt().text == "Other corner or length");
    Session v;
    v.type({"Rectangle", "3Point", "0,0", "10,0", "5,0"});  // third point on the edge
    CHECK(v.run.active() && v.doc.objects().empty());
}

TEST(rect_10_escape_and_undo)
{
    Session s;
    s.type({"Rectangle", "0,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
    s.type({"Rectangle", "0,0", "10,5", "Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(rect_11_menu_entries)
{
    Session a;
    a.run.start("Rectangle", "Center, Corner");
    CHECK(a.run.prompt().text == "Center of rectangle");
    Session b;
    b.run.start("Rectangle", "3 Points");
    b.type({"0,0"});
    CHECK(b.run.prompt().text == "End of first edge");
    Session c;
    c.run.start("Rectangle", "Vertical");
    c.type({"0,0"});
    CHECK(c.run.prompt().text == "End of base edge");
    Session d;
    d.run.start("Rectangle", "Corner to Corner");
    CHECK(d.run.prompt().text == "First corner of rectangle");
}

TEST(rect_12_saved_and_reopened)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5", "Rectangle", "Rounded", "20,0", "30,6", "1"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_rect.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2);
    const auto* pl = back.objects().size() == 2 ? ON_PolylineCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    const auto* pc = back.objects().size() == 2 ? ON_PolyCurve::Cast(back.objects()[1].geometry.get()) : nullptr;
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 5);
    CHECK(pc && pc->IsClosed() && pc->IsValid() && pc->Count() == 8);
    std::filesystem::remove(path);
}

TEST(rect_13_preview)
{
    Session s;
    s.type({"Rectangle", "0,0"});
    auto pv = s.run.preview(P(10, 5));
    CHECK(pv.shapes.size() == 1 && pv.shapes[0].size() == 5);
    CHECK(pv.readout == "10.00 × 5.00 mm");
    Session r;
    r.type({"Rectangle", "Rounded", "0,0", "10,6"});
    pv = r.run.preview(P(1, 1));
    CHECK(pv.shapes.size() == 1 && pv.readout.rfind("R ", 0) == 0);
}

TEST(rectangle_second_corner_in_another_view_stands_up)
{
    // First corner picked in Top, second in Front (user report): the rectangle lies in Front's plane
    // through the first corner, i.e. upright.
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.typed("Rectangle");
    run.setCPlane(ON_xy_plane);
    run.input(dn::Input::picked(ON_3dPoint(2, 3, 0)));
    run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector(1, 0, 0), ON_3dVector(0, 0, 1)));  // Front
    run.input(dn::Input::picked(ON_3dPoint(12, 0, 5)));    // Front's plane is y = 0; the rectangle stays at y = 3
    const auto* c = ON_Curve::Cast(doc.objects().back().geometry.get());
    ON_BoundingBox b = c ? c->BoundingBox() : ON_BoundingBox();
    CHECK(c && std::abs(b.m_min.y - 3) < 1e-9 && std::abs(b.m_max.y - 3) < 1e-9);
    CHECK(c && std::abs(b.m_min.x - 2) < 1e-9 && std::abs(b.m_max.x - 12) < 1e-9 && std::abs(b.m_max.z - 5) < 1e-9);
}

TEST(rect_toolbar_variants)
{
    // The Rectangle flyout's buttons start Rectangle with these options (docs/commands/rectangle.md, section 11).
    {
        Session s;  // "3Point": an edge (here at 45 degrees), then the width
        s.run.start("Rectangle", "3Point");
        s.type({"0,0", "3,3", "-1,1"});
        const auto c = s.corners();
        CHECK(rightAngles(c) && c.size() == 5 && near(c[0], P(0, 0)) && near(c[1], P(3, 3)) &&
              std::abs(c[1].DistanceTo(c[2]) - std::sqrt(2.0)) < 1e-9);
    }
    {
        Session s;  // "Center"
        s.run.start("Rectangle", "Center");
        s.type({"0,0", "3,2"});
        const auto c = s.corners();
        CHECK(rightAngles(c) && c.size() == 5 && std::abs(c[0].DistanceTo(c[1]) * c[1].DistanceTo(c[2]) - 24) < 1e-9);
    }
    {
        Session s;  // "Vertical": upright from the base edge
        s.run.start("Rectangle", "Vertical");
        s.type({"0,0", "4,0", "0,0,3"});
        const auto c = s.corners();
        CHECK(rightAngles(c) && c.size() == 5 && near(c[2], P(4, 0, 3)));
    }
    {
        Session s;  // "Rounded": asks for the corner radius at the end
        s.run.start("Rectangle", "Rounded");
        s.type({"0,0", "10,6", "2"});
        CHECK(ON_PolyCurve::Cast(s.last()) != nullptr && !s.run.active());
    }
}
