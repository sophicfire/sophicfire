// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Object snap tests (docs/commands/osnap.md, items 1-9), with a top-view projection.
#include "core/CommandRunner.h"
#include "core/Snap.h"
#include "testing.h"

#include <cmath>
#include <cstdio>

namespace {
// Top view at 10 px per unit, origin at (100,100), screen y pointing down.
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }

struct Scene {
    dn::Document doc;
    dn::SnapSettings settings;
    Scene()
    {
        doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)));   // horizontal
        // Crosses the horizontal line at (6, 0), away from both lines' midpoints (5, 0) and (7, 2).
        doc.add(ON_LineCurve(ON_3dPoint(4, -4, 0), ON_3dPoint(10, 8, 0)));
        doc.add(ON_LineCurve(ON_3dPoint(20, 0, 0), ON_3dPoint(20, 10, 0))); // vertical, apart
    }
};
}  // namespace

TEST(snap_1_end)
{
    Scene s;
    const auto r = dn::findSnap(s.doc, top, screen(20, 10) + ON_2dVector(3, 4), s.settings);
    CHECK(r.kind == dn::SnapKind::End && r.point == ON_3dPoint(20, 10, 0));
}

TEST(snap_2_mid)
{
    Scene s;
    const auto r = dn::findSnap(s.doc, top, screen(20, 5) + ON_2dVector(4, 0), s.settings);
    CHECK(r.kind == dn::SnapKind::Mid && r.point == ON_3dPoint(20, 5, 0));
}

TEST(snap_3_intersection_is_exact)
{
    Scene s;
    const auto r = dn::findSnap(s.doc, top, screen(6, 0) + ON_2dVector(2, -3), s.settings);
    CHECK(r.kind == dn::SnapKind::Int);
    CHECK(r.point.DistanceTo(ON_3dPoint(6, 0, 0)) < 1e-9);
}

TEST(snap_4_near)
{
    Scene s;
    const auto r = dn::findSnap(s.doc, top, screen(20, 2.5) + ON_2dVector(6, 0), s.settings);
    CHECK(r.kind == dn::SnapKind::Near);
    CHECK(r.point.DistanceTo(ON_3dPoint(20, 2.5, 0)) < 1e-6);
}

TEST(snap_5_end_beats_near)
{
    Scene s;
    // 2 px from the end, and of course 0 px from the line itself.
    const auto r = dn::findSnap(s.doc, top, screen(10, 0) + ON_2dVector(-2, 0), s.settings);
    CHECK(r.kind == dn::SnapKind::End && r.point == ON_3dPoint(10, 0, 0));
}

TEST(snap_6_perpendicular_from_last_point)
{
    Scene s;
    s.settings.on.insert(dn::SnapKind::Perp);
    const ON_3dPoint last(25, 3, 0);  // the foot on the vertical line is (20, 3)
    const auto r = dn::findSnap(s.doc, top, screen(20, 3) + ON_2dVector(5, 5), s.settings, last);
    CHECK(r.kind == dn::SnapKind::Perp && r.point.DistanceTo(ON_3dPoint(20, 3, 0)) < 1e-12);
}

TEST(snap_7_too_far)
{
    Scene s;
    CHECK(!dn::findSnap(s.doc, top, screen(30, 30), s.settings));
}

TEST(snap_8_switched_off)
{
    Scene s;
    const ON_2dPoint nearEnd = screen(20, 10) + ON_2dVector(3, 4);
    s.settings.enabled = false;
    CHECK(!dn::findSnap(s.doc, top, nearEnd, s.settings));
    s.settings.enabled = true;
    s.settings.on.erase(dn::SnapKind::End);
    const auto r = dn::findSnap(s.doc, top, nearEnd, s.settings);
    CHECK(r.kind != dn::SnapKind::End);
}

TEST(snap_9_hidden_layers_are_ignored)
{
    dn::Document doc;
    const int hidden = doc.addLayer({"Hidden", ON_Color(0, 0, 0), false, false});
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0)), hidden);
    CHECK(!dn::findSnap(doc, top, screen(0, 0), dn::SnapSettings{}));
}

TEST(snap_10_line_between_snapped_points_is_exact)
{
    // What the viewport does: the snapped point is what the command receives.
    Scene s;
    dn::CommandRunner run(s.doc);
    run.start("Line");
    run.input(dn::Input::picked(dn::findSnap(s.doc, top, screen(20, 10) + ON_2dVector(2, 2), s.settings).point));
    run.input(dn::Input::picked(dn::findSnap(s.doc, top, screen(5, 0) + ON_2dVector(-9, 0), s.settings).point));
    const auto* l = ON_LineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(l && l->m_line.from == ON_3dPoint(20, 10, 0));
    CHECK(l && l->m_line.to == ON_3dPoint(5, 0, 0));  // the horizontal line's midpoint, exactly
}

// Cen on closed polylines: a polygon or rectangle snaps to the middle of the area it encloses.
namespace {
ON_PolylineCurve closedPolyline(std::vector<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (const ON_3dPoint& p : pts) pl.Append(p);
    pl.Append(pts.front());
    return ON_PolylineCurve(pl);
}
}  // namespace

TEST(snap_cen_polygon)
{
    dn::Document doc;
    dn::SnapSettings settings;
    settings.on.insert(dn::SnapKind::Cen);
    ON_Polyline hex;
    for (int k = 0; k <= 6; ++k)
        hex.Append(ON_3dPoint(30 + 5 * cos(k * ON_PI / 3), 20 + 5 * sin(k * ON_PI / 3), 0));
    doc.add(ON_PolylineCurve(hex));
    // Near the centre, with nothing else close.
    auto r = dn::findSnap(doc, top, screen(30, 20) + ON_2dVector(3, -2), settings);
    CHECK(r.kind == dn::SnapKind::Cen && r.point.DistanceTo(ON_3dPoint(30, 20, 0)) < 1e-9);
    // On the outline, away from corners and midpoints: the centre, as for a circle.
    const ON_3dPoint onEdge = hex[0] + 0.3 * (hex[1] - hex[0]);
    r = dn::findSnap(doc, top, top(onEdge), settings);
    CHECK(r.kind == dn::SnapKind::Cen && r.point.DistanceTo(ON_3dPoint(30, 20, 0)) < 1e-9);
    // A corner right under the cursor still wins.
    r = dn::findSnap(doc, top, top(hex[1]), settings);
    CHECK(r.kind == dn::SnapKind::End);
    // Cen switched off: no centre.
    settings.on.erase(dn::SnapKind::Cen);
    r = dn::findSnap(doc, top, screen(30, 20) + ON_2dVector(3, -2), settings);
    CHECK(r.kind != dn::SnapKind::Cen);
}

TEST(snap_cen_rectangle_and_l_shape)
{
    dn::Document doc;
    dn::SnapSettings settings;
    settings.on.insert(dn::SnapKind::Cen);
    doc.add(closedPolyline({ON_3dPoint(0, 30, 0), ON_3dPoint(8, 30, 0), ON_3dPoint(8, 34, 0), ON_3dPoint(0, 34, 0)}));
    auto r = dn::findSnap(doc, top, screen(4, 32), settings);
    CHECK(r.kind == dn::SnapKind::Cen && r.point.DistanceTo(ON_3dPoint(4, 32, 0)) < 1e-9);
    // L shape: the centroid of the area, (200*(10,5) + 100*(5,15)) / 300, not the corner average.
    dn::Document doc2;
    doc2.add(closedPolyline({ON_3dPoint(0, 0, 0), ON_3dPoint(20, 0, 0), ON_3dPoint(20, 10, 0), ON_3dPoint(10, 10, 0),
                             ON_3dPoint(10, 20, 0), ON_3dPoint(0, 20, 0)}));
    r = dn::findSnap(doc2, top, top(ON_3dPoint(25.0 / 3, 25.0 / 3, 0)), settings);
    CHECK(r.kind == dn::SnapKind::Cen && r.point.DistanceTo(ON_3dPoint(25.0 / 3, 25.0 / 3, 0)) < 1e-9);
}

// 修正 2026-11-24 (the user: a model of dense pipes froze at every mouse move while a command waited): curves whose box
// stays away from the cursor on screen are not searched; arcs still are (an arc's centre lies outside its box).
TEST(snap_far_curves_skipped_arc_centre_kept)
{
    dn::Document doc;
    dn::SnapSettings settings;
    settings.on.insert(dn::SnapKind::Cen);
    // A quarter arc round (50, 50): its box is (50..55, 50..55), the centre a corner outside the arc.
    const ON_Arc quarter(ON_Plane(ON_3dPoint(50, 50, 0), ON_3dVector::ZAxis), 5, ON_PI / 2);
    doc.add(ON_ArcCurve(quarter));
    // Two hundred dense free-form curves far from the cursor.
    for (int k = 0; k < 200; ++k) {
        ON_NurbsCurve c(3, false, 4, 400);
        for (int i = 0; i < 400; ++i) c.SetCV(i, ON_3dPoint(200 + i * 0.25, 200 + k + 0.3 * std::sin(i * 0.7), 0));
        c.MakeClampedUniformKnotVector();
        doc.add(c);
    }
    long calls = 0;
    const dn::Projector counted = [&](const ON_3dPoint& p) {
        ++calls;
        return top(p);
    };
    const auto r = dn::findSnap(doc, counted, screen(50, 50) + ON_2dVector(1, 1), settings);
    CHECK(r.kind == dn::SnapKind::Cen && r.point.DistanceTo(ON_3dPoint(50, 50, 0)) < 1e-9);
    CHECK(calls < 200 * 8 + 2000);  // the far curves' box corners, not their points
    std::printf("     projected %ld points\n", calls);
}
