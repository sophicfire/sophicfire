// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Line command acceptance tests (docs/commands/line.md, section 8), driven by typed input only.
#include <cmath>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "testing.h"

namespace {

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::vector<std::string> log;
    Session()
    {
        run.onMessage([this](const std::string& s) { log.push_back(s); });
    }
    void type(std::initializer_list<const char*> inputs)
    {
        for (const char* t : inputs) run.typed(t);
    }
    const ON_LineCurve* lastLine() const
    {
        return doc.objects().empty() ? nullptr : ON_LineCurve::Cast(doc.objects().back().geometry.get());
    }
    bool said(const std::string& part) const
    {
        for (const auto& l : log)
            if (l.find(part) != std::string::npos) return true;
        return false;
    }
};

bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-12)
{
    return a.DistanceTo(b) <= tol;
}

}  // namespace

TEST(line_1_absolute_points)
{
    Session s;
    s.type({"Line", "0,0,0", "10,0,0"});
    CHECK(!s.run.active());
    const auto* l = s.lastLine();
    CHECK(l != nullptr);
    if (l) {
        CHECK(l->m_line.from == ON_3dPoint(0, 0, 0));  // exact equality, no rounding
        CHECK(l->m_line.to == ON_3dPoint(10, 0, 0));
        CHECK(l->m_line.Length() == 10.0);
    }
    CHECK(s.doc.objects().size() == 1);
}

TEST(line_2_relative_end)
{
    Session s;
    s.type({"Line", "1,2,3", "r1,1,1"});
    const auto* l = s.lastLine();
    CHECK(l && l->m_line.to == ON_3dPoint(2, 3, 4));
    Session t;
    t.type({"line", "1,2,3", "@1,1,1"});  // @ is the same as r; names are case-insensitive
    CHECK(t.lastLine() && t.lastLine()->m_line.to == ON_3dPoint(2, 3, 4));
}

TEST(line_3_polar_end)
{
    Session s;
    s.type({"Line", "0,0", "10<90"});
    const auto* l = s.lastLine();
    CHECK(l && near(l->m_line.to, ON_3dPoint(0, 10, 0)));
    CHECK(l && l->m_line.from == ON_3dPoint(0, 0, 0));
}

TEST(line_4_typed_length_then_direction)
{
    Session s;
    s.type({"Line", "0,0,0", "25"});
    CHECK(s.run.active());
    CHECK(s.run.prompt().text == "Direction of line");
    s.run.input(dn::Input::picked(ON_3dPoint(3, 4, 0)));
    const auto* l = s.lastLine();
    CHECK(l && std::abs(l->m_line.Length() - 25.0) < 1e-12);
    CHECK(l && near(l->m_line.to, ON_3dPoint(15, 20, 0)));
}

TEST(line_5_both_sides)
{
    Session s;
    s.type({"Line", "BothSides", "5,5,0", "10,5,0"});
    const auto* l = s.lastLine();
    CHECK(l && l->m_line.from == ON_3dPoint(0, 5, 0));
    CHECK(l && l->m_line.to == ON_3dPoint(10, 5, 0));
}

TEST(line_6_zero_length_is_refused)
{
    Session s;
    s.type({"Line", "1,1,1", "1,1,1"});
    CHECK(s.doc.objects().empty());
    CHECK(s.run.active());  // still waiting for an end point
    CHECK(s.said("Line length is zero"));
    s.type({"2,1,1"});
    CHECK(s.doc.objects().size() == 1);
}

TEST(line_7_escape_creates_nothing)
{
    Session s;
    s.type({"Line", "0,0,0"});
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().empty());
    CHECK(s.said("Line: cancelled"));
}

TEST(line_enter_at_start_cancels)
{
    Session s;
    s.type({"Line", ""});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().empty());
}

TEST(line_picked_points_and_preview)
{
    Session s;
    s.run.start("Line");
    s.run.input(dn::Input::picked(ON_3dPoint(1, 1, 0)));
    const auto pv = s.run.preview(ON_3dPoint(4, 5, 0));
    CHECK(pv.shapes.size() == 1 && pv.shapes[0].size() == 2 && pv.shapes[0].back() == ON_3dPoint(4, 5, 0));
    CHECK(pv.markers.size() == 1 && pv.markers[0] == ON_3dPoint(1, 1, 0));  // the start point is marked
    CHECK(pv.readout == "5.00 mm");
    CHECK(s.run.preview(ON_3dPoint(1, 1, 0)).shapes.empty());  // no line for a zero length
    s.run.input(dn::Input::picked(ON_3dPoint(4, 5, 0)));
    CHECK(s.lastLine() && std::abs(s.lastLine()->m_line.Length() - 5.0) < 1e-12);
}

TEST(line_vertical_option)
{
    Session s;
    s.type({"Line", "Vertical", "2,3,0", "7"});
    const auto* l = s.lastLine();
    CHECK(l && l->m_line.from == ON_3dPoint(2, 3, 0));
    CHECK(l && l->m_line.to == ON_3dPoint(2, 3, 7));
    Session m;  // started from the menu entry "Vertical to CPlane"
    m.run.start("Line", "Vertical to CPlane");
    // BothSides, Vertical (Yes), then the other ways of drawing (docs/commands/line_options_1.md, line_options_2.md,
    // Extension: draw_partials_finish.md).
    CHECK(m.run.prompt().options.size() == 9 && m.run.prompt().options[1].name == "Vertical" && m.run.prompt().options[1].value == "Yes");
}

TEST(line_uses_the_construction_plane)
{
    Session s;
    s.run.setCPlane(ON_zx_plane);  // a Front-view plane: x to the right, z up
    s.type({"Line", "0,0", "10,5"});
    const auto* l = s.lastLine();
    // ON_zx_plane's x axis is world z and its y axis is world x, so "10,5" lands at (5,0,10).
    CHECK(l && near(l->m_line.to, ON_zx_plane.PointAt(10, 5)));
}

TEST(line_unknown_input_keeps_waiting)
{
    Session s;
    s.type({"Line", "abc"});
    CHECK(s.run.active());
    CHECK(s.said("Unknown input"));
}

TEST(unimplemented_command_is_reported)
{
    Session s;
    s.type({"AnimationTools"});  // a renderer command, skipped (Paraboloid, then Bounce, used here before, are made now)
    CHECK(!s.run.active());
    CHECK(s.said("AnimationTools: not implemented yet"));
    CHECK(dn::createCommand("_LINE") != nullptr);
}

TEST(lines_are_created_on_the_current_layer)
{
    Session s;
    s.doc.setCurrentLayer(3);
    s.type({"Line", "0,0", "1,0"});
    CHECK(!s.doc.objects().empty() && s.doc.objects().back().layer == 3);
}

TEST(line_toolbar_variants)
{
    // The Lines flyout's working buttons start Line with these options (docs/commands/line.md).
    {
        Session s;
        s.run.start("Line", "BothSides");
        s.type({"0,0", "3,0"});
        const auto* l = s.lastLine();
        CHECK(l && near(l->m_line.from, ON_3dPoint(-3, 0, 0)) && near(l->m_line.to, ON_3dPoint(3, 0, 0)));
    }
    {
        Session s;
        s.run.start("Line", "Vertical");
        s.type({"1,1", "5"});
        const auto* l = s.lastLine();
        CHECK(l && near(l->m_line.from, ON_3dPoint(1, 1, 0)) && near(l->m_line.to, ON_3dPoint(1, 1, 5)));
    }
    {
        Session s;  // right click of Vertical
        s.run.start("Line", "Vertical, BothSides");
        s.type({"1,1", "5"});
        const auto* l = s.lastLine();
        CHECK(l && near(l->m_line.from, ON_3dPoint(1, 1, -5)) && near(l->m_line.to, ON_3dPoint(1, 1, 5)));
    }
}
