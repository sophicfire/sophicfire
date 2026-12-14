// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Ortho and repeating the last command (docs/commands/ortho_repeat.md, section 4).
#include "core/CommandRunner.h"
#include "core/PointInput.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-12) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
}  // namespace

TEST(ortho_1_2_along_x_or_y)
{
    CHECK(near(dn::orthoPoint(P(0, 0), P(10, 3), ON_xy_plane), P(10, 0)));
    CHECK(near(dn::orthoPoint(P(0, 0), P(2, 9), ON_xy_plane), P(0, 9)));
    CHECK(near(dn::orthoPoint(P(1, 1), P(-5, 2), ON_xy_plane), P(-5, 1)));
    // At the base point's height above the construction plane.
    CHECK(near(dn::orthoPoint(P(0, 0, 4), P(10, 3, 0), ON_xy_plane), P(10, 0, 4)));
    // In another construction plane (Front: x and z).
    CHECK(near(dn::orthoPoint(P(0, 0, 0), P(3, 0, 8), ON_zx_plane), P(0, 0, 8)));
}

TEST(ortho_base_is_the_commands_last_point)
{
    Session s;
    s.type({"Line"});
    CHECK(!s.run.orthoBase());  // no point yet: no Ortho
    s.run.input(dn::Input::picked(P(1, 2)));
    CHECK(s.run.orthoBase() && near(*s.run.orthoBase(), P(1, 2)));
    s.run.input(dn::Input::escape());
    s.type({"Polyline", "0,0", "5,0"});  // typed points count too
    CHECK(s.run.orthoBase() && near(*s.run.orthoBase(), P(5, 0)));
    s.run.input(dn::Input::escape());
    s.type({"Circle"});  // a new command starts without one, though the last point is remembered
    CHECK(!s.run.orthoBase());
    s.run.input(dn::Input::escape());
}

TEST(repeat_7_8_last_command_with_its_options)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    CHECK(!s.run.active() && s.run.canRepeat());
    CHECK(s.run.repeatLast() && s.run.runningName() == "Circle");
    s.run.input(dn::Input::escape());
    s.run.start("Arc", "Start, End, Radius");
    s.run.input(dn::Input::escape());
    CHECK(s.run.repeatLast());
    s.type({"0,0", "10,0"});
    CHECK(s.run.prompt().text == "Radius");  // the same way of drawing
    s.run.input(dn::Input::escape());
}

TEST(repeat_9_not_undo)
{
    Session s;
    s.type({"Circle", "0,0", "5", "Undo"});
    CHECK(s.run.repeatLast() && s.run.runningName() == "Circle");
    s.run.input(dn::Input::escape());
}

TEST(repeat_10_enter_with_nothing_typed)
{
    Session s;
    s.type({"", "Line", "0,0", "10,0"});  // nothing to repeat at first
    CHECK(s.doc.objects().size() == 1);
    s.type({""});  // Line again
    CHECK(s.run.active() && s.run.runningName() == "Line");
    s.type({"0,5", "10,5"});
    CHECK(s.doc.objects().size() == 2);
}
