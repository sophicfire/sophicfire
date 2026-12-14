// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Rotate, Rotate3D, Scale, Scale2D, Mirror (docs/commands/rotate_scale_mirror.md, items 1-11).
#include <cmath>

#include "core/CommandRunner.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId id = 0;
    explicit Session(ON_3dPoint a = ON_3dPoint(0, 0, 0), ON_3dPoint b = ON_3dPoint(10, 0, 0))
    {
        id = doc.add(ON_LineCurve(a, b));
        doc.select(id);
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    ON_Line line(dn::ObjectId which) const
    {
        const dn::Object* o = doc.find(which);
        const auto* l = o ? ON_LineCurve::Cast(o->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-12) { return a.DistanceTo(b) <= tol; }
}  // namespace

TEST(transform_1_rotate_by_angle)
{
    Session s;
    s.type({"Rotate", "0,0,0", "90"});
    CHECK(!s.run.active());
    CHECK(near(s.line(s.id).from, ON_3dPoint(0, 0, 0)) && near(s.line(s.id).to, ON_3dPoint(0, 10, 0)));
    CHECK(s.doc.isSelected(s.id));
}

TEST(transform_2_rotate_by_reference_points)
{
    Session s;
    s.type({"Rotate", "0,0", "10,0", "0,10"});
    CHECK(near(s.line(s.id).to, ON_3dPoint(0, 10, 0)));
    Session t;  // clockwise reference: -90 degrees
    t.type({"Rotate", "0,0", "10,0", "0,-3"});
    CHECK(near(t.line(t.id).to, ON_3dPoint(0, -10, 0)));
}

TEST(transform_3_rotate_copy)
{
    Session s;
    s.type({"Rotate", "Copy", "0,0", "90"});
    CHECK(s.run.active());  // Copy keeps going until Enter or Esc
    s.type({""});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.line(s.id).to == ON_3dPoint(10, 0, 0));  // original untouched
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && sel[0] != s.id && near(s.line(sel[0]).to, ON_3dPoint(0, 10, 0)));
}

TEST(transform_4_rotate3d_about_an_axis)
{
    Session s(ON_3dPoint(0, 0, 0), ON_3dPoint(0, 1, 0));
    s.type({"Rotate3D", "0,0,0", "1,0,0", "90"});
    CHECK(near(s.line(s.id).to, ON_3dPoint(0, 0, 1)));
}

TEST(transform_5_scale_by_factor)
{
    Session s;
    s.type({"Scale", "0,0,0", "2"});
    CHECK(s.line(s.id).from == ON_3dPoint(0, 0, 0));
    CHECK(near(s.line(s.id).to, ON_3dPoint(20, 0, 0)));
}

TEST(transform_6_scale_by_reference_points)
{
    Session s;
    s.type({"Scale", "0,0", "10,0", "25,0"});
    CHECK(near(s.line(s.id).to, ON_3dPoint(25, 0, 0)));
}

TEST(transform_7_scale2d_keeps_height)
{
    Session s(ON_3dPoint(1, 1, 5), ON_3dPoint(2, 2, 5));
    s.type({"Scale2D", "0,0,0", "2"});
    CHECK(near(s.line(s.id).from, ON_3dPoint(2, 2, 5)) && near(s.line(s.id).to, ON_3dPoint(4, 4, 5)));
}

TEST(transform_8_mirror_copies_by_default)
{
    Session s(ON_3dPoint(2, 1, 0), ON_3dPoint(5, 1, 0));
    s.type({"Mirror", "0,0", "0,10"});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.line(s.id).from == ON_3dPoint(2, 1, 0));
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && near(s.line(sel[0]).from, ON_3dPoint(-2, 1, 0)) && near(s.line(sel[0]).to, ON_3dPoint(-5, 1, 0)));
}

TEST(transform_9_mirror_without_copy)
{
    Session s(ON_3dPoint(2, 1, 0), ON_3dPoint(5, 1, 0));
    s.type({"Mirror", "Copy", "0,0", "0,10"});
    CHECK(s.doc.objects().size() == 1);
    CHECK(near(s.line(s.id).from, ON_3dPoint(-2, 1, 0)));
}

TEST(transform_10_undo_restores)
{
    for (const char* cmd : {"Rotate", "Scale", "Scale2D"}) {
        Session s;
        s.type({cmd, "0,0,0", "3"});
        s.type({"Undo"});
        CHECK(s.line(s.id).to == ON_3dPoint(10, 0, 0));
    }
    Session m;
    m.type({"Mirror", "Copy", "0,0", "0,10", "Undo"});
    CHECK(m.line(m.id).to == ON_3dPoint(10, 0, 0));
}

TEST(transform_11_degenerate_input_is_refused)
{
    Session s;
    s.type({"Scale", "0,0,0", "0"});
    CHECK(s.run.active());  // factor 0 refused; still waiting
    s.run.input(dn::Input::escape());
    Session r;
    r.type({"Rotate3D", "1,1,1", "1,1,1"});
    CHECK(r.run.active());  // zero-length axis refused
    r.run.input(dn::Input::escape());
    Session m;
    m.type({"Mirror", "3,3", "3,3"});
    CHECK(m.run.active() && m.doc.objects().size() == 1);
    CHECK(s.line(s.id).to == ON_3dPoint(10, 0, 0));
}

TEST(transform_preview_follows_the_second_reference)
{
    Session s;
    s.type({"Rotate", "0,0", "10,0"});
    const auto pv = s.run.preview(ON_3dPoint(0, 5, 0));
    CHECK(pv.shapes.size() == 1 && near(pv.shapes[0].back(), ON_3dPoint(0, 10, 0)));
    // Guides: both reference directions and the 90-degree arc of radius 10 from (10,0) to (0,10).
    CHECK(pv.guides.size() == 3);
    if (pv.guides.size() == 3) {
        const auto& arc = pv.guides[2];
        CHECK(near(arc.front(), ON_3dPoint(10, 0, 0)) && near(arc.back(), ON_3dPoint(0, 10, 0), 1e-9));
        bool onCircle = true;
        for (const auto& p : arc) onCircle &= std::abs(p.DistanceTo(ON_3dPoint(0, 0, 0)) - 10) < 1e-9;
        CHECK(onCircle);
    }
    CHECK(pv.markers.size() == 2);  // centre and first reference point
    CHECK(pv.readout == "90.00\u00B0");
}

TEST(transform_preview_circle_before_the_first_reference)
{
    Session s;
    s.type({"Rotate", "0,0"});
    const auto pv = s.run.preview(ON_3dPoint(3, 4, 0));
    CHECK(pv.markers.size() == 1 && pv.shapes.empty());
    bool circle = !pv.guides.empty();
    for (const auto& p : pv.guides.empty() ? dn::PreviewPolyline{} : pv.guides[0])
        circle &= std::abs(p.DistanceTo(ON_3dPoint(0, 0, 0)) - 5) < 1e-9;
    CHECK(circle);  // a circle through the cursor around the centre
}

TEST(transform_preview_scale_readout)
{
    Session s;
    s.type({"Scale", "0,0", "10,0"});
    CHECK(s.run.preview(ON_3dPoint(25, 0, 0)).readout == "\u00D72.5000");
}

// Copy=Yes repeats: Rotate, Rotate3D, Scale and Scale2D keep making copies until Enter or Esc.
TEST(transform_13_rotate_copy_repeats_until_escape)
{
    Session s;
    s.type({"Rotate", "Copy", "0,0", "90", "180", "270"});
    CHECK(s.run.active());
    CHECK(s.run.prompt().text == "Angle or first reference point. Press Enter when done");
    s.run.input(dn::Input::escape());  // Esc keeps the copies made so far
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 4);
    CHECK(s.line(s.id).to == ON_3dPoint(10, 0, 0));  // every copy is made from the original
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 3);
    bool up = false, left = false, down = false;
    for (dn::ObjectId id : sel) {
        up = up || near(s.line(id).to, ON_3dPoint(0, 10, 0));
        left = left || near(s.line(id).to, ON_3dPoint(-10, 0, 0), 1e-9);
        down = down || near(s.line(id).to, ON_3dPoint(0, -10, 0), 1e-9);
    }
    CHECK(up && left && down);
    s.type({"Undo"});  // the whole command is one undo step
    CHECK(s.doc.objects().size() == 1);
}

TEST(transform_14_rotate_copy_repeats_second_reference)
{
    Session s;
    s.type({"Rotate", "Copy", "0,0", "10,0", "0,10", "-10,0"});
    CHECK(s.run.prompt().text == "Second reference point. Press Enter when done");
    s.type({""});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
}

TEST(transform_15_scale_copy_repeats_and_escape_before_copy_cancels)
{
    Session s;
    s.type({"Scale", "Copy", "0,0,0", "2", "3", ""});
    CHECK(s.doc.objects().size() == 3);
    Session t;
    t.type({"Rotate", "Copy", "0,0"});
    t.run.input(dn::Input::escape());
    CHECK(!t.run.active() && t.doc.objects().size() == 1);
    Session m;  // Mirror still makes one copy and ends
    m.type({"Mirror", "0,0", "0,10"});
    CHECK(!m.run.active() && m.doc.objects().size() == 2);
}

// While moving or rotating, the preview is highlighted and the originals are drawn plainly.
TEST(transform_16_preview_highlights_the_moving_objects)
{
    Session s;
    s.type({"Move", "0,0"});
    auto pv = s.run.preview(ON_3dPoint(3, 4, 0));
    CHECK(pv.highlight && pv.quiet.size() == 1 && pv.quiet[0] == s.id && !pv.shapes.empty());
    s.run.input(dn::Input::escape());
    s.doc.select(s.id);
    s.type({"Rotate", "0,0", "10,0"});
    pv = s.run.preview(ON_3dPoint(0, 10, 0));
    CHECK(pv.highlight && pv.quiet.size() == 1 && pv.quiet[0] == s.id);
    s.run.input(dn::Input::escape());
}
