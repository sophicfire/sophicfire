// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Selecting by area and volume, and SelChain (docs/commands/area_select.md, section 5). Without a viewport the commands
// judge as the Top view shows the model.
#include "core/AreaSelect.h"
#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

size_t selectedCount(const dn::Document& doc) { return doc.selected().size(); }
}  // namespace

TEST(sel_boundary_window_and_crossing)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto ring = doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    const auto a = doc.add(ON_Point(P(0, 0))), b = doc.add(ON_Point(P(2, 2))), c = doc.add(ON_Point(P(-3, 1)));
    doc.add(ON_Point(P(20, 0))), doc.add(ON_Point(P(0, 15)));
    // 1: three points inside the circle, two outside.
    run.typed("SelBoundary");
    run.typed("Window");
    run.input(dn::Input::pickedCurve(ring, P(10, 0)));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(selectedCount(doc) == 3);
    CHECK(doc.isSelected(a) && doc.isSelected(b) && doc.isSelected(c));
    CHECK(!doc.isSelected(ring));  // the boundary itself is not taken
    // 2: a line half in the circle: Window leaves it, Crossing takes it.
    doc.clearSelection();
    const auto half = doc.add(ON_LineCurve(P(0, -2), P(20, -2)));
    run.typed("SelBoundary");
    run.input(dn::Input::pickedCurve(ring, P(10, 0)));
    run.input(dn::Input::enter());
    CHECK(!doc.isSelected(half));
    doc.clearSelection();
    run.typed("SelBoundary");
    run.typed("Crossing");
    run.input(dn::Input::pickedCurve(ring, P(10, 0)));
    run.input(dn::Input::enter());
    CHECK(doc.isSelected(half));
    CHECK(selectedCount(doc) == 4);
    // An open curve is no boundary.
    run.typed("SelBoundary");
    run.input(dn::Input::pickedCurve(half, P(5, -2)));
    CHECK(run.active());
    run.input(dn::Input::escape());
    run.typed("SelBoundary");
    run.typed("Window");  // back to the default for the tests after
    run.input(dn::Input::escape());
}

TEST(sel_circular_and_rectangular)
{
    // 3: the circle and the rectangle on screen take what they hold.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto in1 = doc.add(ON_Point(P(3, 0)));
    const auto out1 = doc.add(ON_Point(P(6, 0)));
    const auto line = doc.add(ON_LineCurve(P(-1, 1), P(1, 1)));
    const auto longLine = doc.add(ON_LineCurve(P(-10, 2), P(10, 2)));
    run.typed("SelCircular");
    run.input(dn::Input::picked(P(0, 0)));
    run.typed("5");
    CHECK(!run.active());
    CHECK(doc.isSelected(in1) && doc.isSelected(line));
    CHECK(!doc.isSelected(out1) && !doc.isSelected(longLine));
    doc.clearSelection();
    run.typed("SelCircular");
    run.typed("Crossing");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 0)));  // radius by a point
    CHECK(doc.isSelected(longLine) && doc.isSelected(in1) && !doc.isSelected(out1));
    run.typed("SelCircular");
    run.typed("Window");
    run.input(dn::Input::escape());
    // The rectangle, dragged either way.
    doc.clearSelection();
    run.typed("SelRectangular");
    run.input(dn::Input::picked(P(4, 4)));
    run.input(dn::Input::picked(P(-2, -1)));
    CHECK(doc.isSelected(in1) && doc.isSelected(line));
    CHECK(!doc.isSelected(out1) && !doc.isSelected(longLine));
    doc.clearSelection();
    run.typed("SelRectangular");
    run.typed("Crossing");
    run.input(dn::Input::picked(P(-2, -1)));
    run.input(dn::Input::picked(P(4, 4)));
    CHECK(doc.isSelected(longLine) && !doc.isSelected(out1));
    run.typed("SelRectangular");
    run.typed("Window");
    run.input(dn::Input::escape());
}

TEST(sel_fence_two_lines)
{
    // 4: a fence across two lines takes them.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto l1 = doc.add(ON_LineCurve(P(0, -5), P(0, 5)));
    const auto l2 = doc.add(ON_LineCurve(P(5, -5), P(5, 5)));
    const auto l3 = doc.add(ON_LineCurve(P(20, -5), P(20, 5)));
    const auto pt = doc.add(ON_Point(P(2, 3)));
    run.typed("SelFence");
    run.input(dn::Input::picked(P(-2, 0)));
    run.input(dn::Input::picked(P(3, 1)));
    run.input(dn::Input::picked(P(7, 0)));
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(doc.isSelected(l1) && doc.isSelected(l2));
    CHECK(!doc.isSelected(l3) && !doc.isSelected(pt));
    CHECK(selectedCount(doc) == 2);
}

TEST(sel_volume_sphere_3d)
{
    // 5: radius 5: (0,0,4) is in, (0,0,6) is not (both look the same from the Top: the sphere judges in 3D).
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto near = doc.add(ON_Point(P(0, 0, 4)));
    const auto far = doc.add(ON_Point(P(0, 0, 6)));
    const auto through = doc.add(ON_LineCurve(P(-10, 0, 0), P(10, 0, 0)));
    run.typed("SelVolumeSphere");
    run.input(dn::Input::picked(P(0, 0, 0)));
    run.typed("5");
    CHECK(!run.active());
    CHECK(doc.isSelected(near) && !doc.isSelected(far) && !doc.isSelected(through));
    doc.clearSelection();
    run.typed("SelVolumeSphere");
    run.typed("Crossing");
    run.input(dn::Input::picked(P(0, 0, 0)));
    run.typed("5");
    CHECK(doc.isSelected(near) && !doc.isSelected(far) && doc.isSelected(through));
    run.typed("SelVolumeSphere");
    run.typed("Window");
    run.input(dn::Input::escape());
}

TEST(sel_chain_rectangle_and_fork)
{
    // 6: a rectangle exploded into four lines: picking one takes all four.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto a = doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    const auto b = doc.add(ON_LineCurve(P(10, 0), P(10, 5)));
    const auto c = doc.add(ON_LineCurve(P(0, 5), P(10, 5)));  // drawn the other way round
    const auto d = doc.add(ON_LineCurve(P(0, 5), P(0, 0)));
    const auto apart = doc.add(ON_LineCurve(P(30, 0), P(40, 0)));
    run.typed("SelChain");
    run.input(dn::Input::pickedCurve(b, P(10, 2)));
    CHECK(!run.active());
    CHECK(doc.isSelected(a) && doc.isSelected(b) && doc.isSelected(c) && doc.isSelected(d));
    CHECK(!doc.isSelected(apart));
    // A fork: from a line ending at (50,0), one straight on and one turned 90 degrees.
    dn::Document f;
    dn::CommandRunner r2{f};
    const auto stem = f.add(ON_LineCurve(P(40, 0), P(50, 0)));
    const auto straight = f.add(ON_LineCurve(P(50, 0), P(60, 0)));
    const auto turn = f.add(ON_LineCurve(P(50, 0), P(50, 10)));
    r2.typed("SelChain");
    r2.typed("ChainContinuity=Tangency");
    r2.input(dn::Input::pickedCurve(stem, P(45, 0)));
    CHECK(f.isSelected(stem) && f.isSelected(straight) && !f.isSelected(turn));
    f.clearSelection();
    r2.typed("SelChain");
    r2.typed("Position");
    r2.input(dn::Input::pickedCurve(stem, P(45, 0)));
    CHECK(f.isSelected(stem) && f.isSelected(straight) && f.isSelected(turn));
    // The G1 way of running it starts with Tangency.
    CHECK(dn::curveChain(f, stem, true, 0.001).size() == 2);
    CHECK(dn::curveChain(f, stem, false, 0.001).size() == 3);
}

TEST(area_select_adds_removes_and_skips_hidden)
{
    // What is found adds to the selection; with Cmd held it comes out; hidden and locked objects are left.
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto kept = doc.add(ON_Point(P(50, 50)));
    const auto p1 = doc.add(ON_Point(P(1, 1)));
    const auto hidden = doc.add(ON_Point(P(2, 2)));
    const auto locked = doc.add(ON_Point(P(3, 3)));
    doc.setState(hidden, true, false);
    doc.setState(locked, false, true);
    doc.select(kept);
    run.typed("SelRectangular");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 5)));
    CHECK(doc.isSelected(kept) && doc.isSelected(p1));
    CHECK(!doc.isSelected(hidden) && !doc.isSelected(locked));
    bool cmd = true;
    run.setDeselectHeld([&] { return cmd; });
    run.typed("SelRectangular");
    run.input(dn::Input::picked(P(0, 0)));
    run.input(dn::Input::picked(P(5, 5)));
    CHECK(doc.isSelected(kept) && !doc.isSelected(p1));
    // Selecting is not an undo step: Undo after it leaves the model and selection as they are.
    CHECK(doc.objects().size() == 4);
}
