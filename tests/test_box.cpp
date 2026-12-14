// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Box (docs/commands/box.md).
#include <cmath>
#include <filesystem>

#include "core/Boolean.h"
#include "core/CommandRunner.h"
#include "core/PointInput.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "core/commands/LastHeight.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    void pick(const ON_3dPoint& p) { run.input(dn::Input::picked(p)); }
    const ON_Brep* last() const
    {
        return doc.objects().empty() ? nullptr : ON_Brep::Cast(doc.objects().back().geometry.get());
    }
};

// A closed box with these extents (its bounding box) and outward normals.
bool boxIs(const ON_Brep* b, const ON_3dPoint& lo, const ON_3dPoint& hi)
{
    if (!b || !b->IsValid() || !b->IsSolid() || b->m_F.Count() != 6) return false;
    const ON_BoundingBox bb = b->BoundingBox();
    const double v = dn::untrimmedVolume(*b);
    const ON_3dVector d = hi - lo;
    return bb.m_min.DistanceTo(lo) < 1e-9 && bb.m_max.DistanceTo(hi) < 1e-9 && std::abs(v - d.x * d.y * d.z) < 1e-6;
}
}  // namespace

TEST(box_1_corners_and_height)
{
    Session s;
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.pick(P(10, 6));
    CHECK(s.run.active());
    s.run.preview(P(10, 6, 4));
    s.pick(P(3, 3, 4));  // the height is measured square to the base
    CHECK(!s.run.active() && boxIs(s.last(), P(0, 0, 0), P(10, 6, 4)));
    CHECK(s.doc.selected().size() == 1);
    CHECK(s.doc.objects().size() == 1);
}

TEST(box_2_typed_sizes_toward_the_cursor)
{
    Session s;
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.run.preview(P(-3, -3));  // the cursor to the lower left
    s.run.typed("10");
    s.run.typed("6");
    s.run.typed("4");
    CHECK(boxIs(s.last(), P(-10, -6, 0), P(0, 0, 4)));
}

TEST(box_3_downwards)
{
    Session s;
    s.run.typed("Box");
    s.run.typed("0,0,0");
    s.run.typed("5,5,0");
    s.run.typed("-3");
    CHECK(boxIs(s.last(), P(0, 0, -3), P(5, 5, 0)));
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.pick(P(5, 5));
    s.run.preview(P(1, 1, -2));
    s.run.typed("3");  // toward the cursor, below
    CHECK(boxIs(s.last(), P(0, 0, -3), P(5, 5, 0)));
}

TEST(box_4_both_sides)
{
    Session s;
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.pick(P(4, 4));
    s.run.typed("BothSides");
    s.run.typed("2");
    CHECK(boxIs(s.last(), P(0, 0, -2), P(4, 4, 2)));
}

TEST(box_5_center_3point_vertical)
{
    Session s;
    s.run.typed("Box");
    s.run.typed("Center");
    s.pick(P(0, 0));
    s.pick(P(3, 2));
    s.run.typed("5");
    CHECK(boxIs(s.last(), P(-3, -2, 0), P(3, 2, 5)));
    // 3Point: a base edge at 45 degrees, then its width, then the height.
    s.run.typed("Box");
    s.run.typed("3Point");
    s.pick(P(0, 0));
    s.pick(P(3, 3));
    s.pick(P(-1, 1));
    s.pick(P(0, 0, 2));
    const ON_Brep* b = s.last();
    CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - std::sqrt(18.0) * std::sqrt(2.0) * 2) < 1e-6);
    // Vertical: the base stands up on the edge (0,0)-(4,0), 3 high; then 2 thick toward +y.
    s.run.typed("Box");
    s.run.typed("Vertical");
    s.pick(P(0, 0));
    s.pick(P(4, 0));
    s.pick(P(0, 0, 3));
    s.pick(P(1, 2, 1));
    CHECK(boxIs(s.last(), P(0, 0, 0), P(4, 2, 3)));
}

TEST(box_6_other_construction_plane)
{
    Session s;
    s.run.setCPlane(ON_Plane(ON_3dPoint::Origin, ON_3dVector::XAxis, ON_3dVector::ZAxis));  // Front: normal -y
    s.run.typed("Box");
    s.pick(P(0, 0, 0));
    s.pick(P(4, 0, 3));
    s.run.typed("2");
    CHECK(boxIs(s.last(), P(0, -2, 0), P(4, 0, 3)));
}

TEST(box_7_zero_and_escape)
{
    Session s;
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.pick(P(5, 0));  // no width
    CHECK(s.run.active());
    s.pick(P(5, 5));
    s.run.typed("0");
    CHECK(s.run.active() && s.said.find("must not be zero") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().empty());
}

TEST(box_8_then_boolean_and_undo)
{
    Session s;
    s.run.typed("Box");
    s.run.typed("0,0,0");
    s.run.typed("10,10,0");
    s.run.typed("10");
    s.run.typed("Box");
    s.run.typed("5,5,5");
    s.run.typed("15,15,0");
    s.run.typed("10");
    CHECK(s.doc.objects().size() == 2);
    const auto a = s.doc.objects()[0].id, b = s.doc.objects()[1].id;
    s.doc.setSelection({a});
    s.run.typed("BooleanDifference");
    s.doc.setSelection({b});
    s.run.typed("");
    CHECK(s.doc.objects().size() == 1 && s.last() && s.last()->IsSolid());
    s.run.typed("Undo");
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 1);
}

TEST(box_9_saved_and_reopened)
{
    Session s;
    s.run.typed("Box");
    s.run.typed("1,2,3");
    s.run.typed("4,7,3");
    s.run.typed("2");
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_box.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* b = back.objects().empty() ? nullptr : ON_Brep::Cast(back.objects()[0].geometry.get());
    CHECK(boxIs(b, P(1, 2, 3), P(4, 7, 5)));
    std::filesystem::remove(path);
}

TEST(box_height_line_starts_at_the_last_corner)
{
    // The viewports turn the cursor into a height along this line; in the view looking down it (where
    // the base was drawn), the cursor's distance from its start is the height (user report: the base
    // vanished there). So it must start at the corner given last.
    Session s;
    s.run.typed("Box");
    s.pick(P(0, 0));
    s.pick(P(10, 6));
    auto line = s.run.prompt().constrainTo;
    CHECK(line && line->from.DistanceTo(P(10, 6)) < 1e-9);
    CHECK(line && std::abs(line->Direction().z) > 0 && std::abs(line->Direction().x) < 1e-12 && std::abs(line->Direction().y) < 1e-12);
    s.run.input(dn::Input::escape());
    // Vertical: the base's height (square to the construction plane) from the end of its base edge.
    s.run.typed("Box");
    s.run.typed("Vertical");
    s.pick(P(0, 0));
    s.pick(P(10, 0));
    line = s.run.prompt().constrainTo;
    CHECK(line && line->from.DistanceTo(P(10, 0)) < 1e-9 && std::abs(line->Direction().x) < 1e-12 && std::abs(line->Direction().y) < 1e-12);
}

TEST(box_toolbar_variants)
{
    // The Box flyout's buttons start Box with these options (docs/commands/box.md, section 8).
    {
        Session s;  // "3 points, height": a tilted base edge, its width, then the height
        s.run.start("Box", "3 points, height");
        s.pick(P(0, 0));
        s.pick(P(3, 3));
        s.pick(P(-1, 1));
        s.run.typed("2");
        const ON_Brep* b = s.last();
        CHECK(b && b->IsSolid() && std::abs(dn::untrimmedVolume(*b) - std::sqrt(18.0) * std::sqrt(2.0) * 2) < 1e-6);
    }
    {
        Session s;  // right click: "center, corner, height"
        s.run.start("Box", "center, corner, height");
        s.pick(P(0, 0));
        s.pick(P(3, 2));
        s.run.typed("5");
        CHECK(boxIs(s.last(), P(-3, -2, 0), P(3, 2, 5)));
    }
}

TEST(box_10_enter_makes_squares_and_cubes)
{
    // Rectangle: a length, then Enter for the width.
    for (const char* mode : {"", "Center"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        run.typed("Rectangle");
        if (*mode) run.typed(mode);
        run.typed("0,0");
        run.typed("10");
        CHECK(run.prompt().text.find("Enter to use the length") != std::string::npos);
        run.input(dn::Input::enter());
        CHECK(!run.active() && doc.objects().size() == 1);
        const auto box = doc.objects().back().geometry->BoundingBox();
        CHECK(std::abs(box.m_max.x - box.m_min.x - 10) < 1e-9 && std::abs(box.m_max.y - box.m_min.y - 10) < 1e-9);
    }
    // 3Point: the first edge, then Enter.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        for (const char* t : {"Rectangle", "3Point", "0,0", "6,8"}) run.typed(t);
        run.input(dn::Input::enter());
        CHECK(!run.active() && doc.objects().size() == 1);
        const auto* c = ON_Curve::Cast(doc.objects().back().geometry.get());
        ON_3dPoint corner = ON_3dPoint::UnsetPoint;
        if (const auto* pl = ON_PolylineCurve::Cast(c)) corner = pl->m_pline[2];
        CHECK(c && corner.IsValid() && std::abs(corner.DistanceTo(ON_3dPoint(6, 8, 0)) - 10) < 1e-9);
    }
    // Box: a length, Enter for the width, Enter for the height: a cube.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        // Batch 27B: Enter takes the last height given to Box; with none yet (forgotten here: other tests ran Box), the
        // width.
        dn::lastHeight("Box").reset();
        for (const char* t : {"Box", "0,0", "10"}) run.typed(t);
        run.input(dn::Input::enter());
        CHECK(run.active() && run.prompt().text.find("Enter to use the width") != std::string::npos);
        run.input(dn::Input::enter());
        CHECK(!run.active() && doc.objects().size() == 1);
        const auto box = doc.objects().back().geometry->BoundingBox();
        CHECK(std::abs(box.m_max.x - box.m_min.x - 10) < 1e-9 && std::abs(box.m_max.y - box.m_min.y - 10) < 1e-9 &&
              std::abs(box.m_max.z - box.m_min.z - 10) < 1e-9);
        // Center, and a typed height after the square.
        for (const char* t : {"Box", "Center", "50,0", "8"}) run.typed(t);
        run.input(dn::Input::enter());
        run.typed("3");
        const auto b2 = doc.objects().back().geometry->BoundingBox();
        CHECK(doc.objects().size() == 2 && std::abs(b2.m_max.x - b2.m_min.x - 8) < 1e-9 && std::abs(b2.m_max.y - b2.m_min.y - 8) < 1e-9 &&
              std::abs(b2.m_max.z - b2.m_min.z - 3) < 1e-9 && std::abs(b2.Center().x - 50) < 1e-9);
    }
    // Enter before a length is given still cancels.
    {
        dn::Document doc;
        dn::CommandRunner run(doc);
        for (const char* t : {"Box", "0,0"}) run.typed(t);
        run.input(dn::Input::enter());
        CHECK(!run.active() && doc.objects().empty());
    }
}

TEST(box_11_ortho_makes_a_square)
{
    // While the opposite corner is asked for, Ortho (Shift held) puts it on a diagonal: a square.
    for (const char* mode : {"", "Center"}) {
        dn::Document doc;
        dn::CommandRunner run(doc);
        run.typed("Box");
        if (*mode) run.typed(mode);
        run.typed("1,2");
        CHECK(run.prompt().orthoSquare && run.prompt().orthoFrom && run.prompt().orthoFrom->DistanceTo(ON_3dPoint(1, 2, 0)) < 1e-12);
        const ON_3dPoint q = dn::squarePoint(*run.prompt().orthoFrom, ON_3dPoint(9, 5, 0), ON_xy_plane);
        CHECK(std::abs(std::abs(q.x - 1) - std::abs(q.y - 2)) < 1e-12 && q.x > 1 && q.y > 2);
        run.input(dn::Input::picked(q));
        run.typed("4");
        const auto box = doc.objects().back().geometry->BoundingBox();
        CHECK(std::abs((box.m_max.x - box.m_min.x) - (box.m_max.y - box.m_min.y)) < 1e-9);
    }
    // Other quadrants, and a tilted plane.
    const ON_3dPoint q = dn::squarePoint(ON_3dPoint(0, 0, 0), ON_3dPoint(-3, 7, 0), ON_xy_plane);
    CHECK(q.DistanceTo(ON_3dPoint(-5, 5, 0)) < 1e-12);
    // After a typed length the width is free again: no square from Ortho there.
    dn::Document doc;
    dn::CommandRunner run(doc);
    for (const char* t : {"Rectangle", "0,0", "10"}) run.typed(t);
    CHECK(!run.prompt().orthoSquare);
}
