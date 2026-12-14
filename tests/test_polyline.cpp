// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Polyline and Lines (docs/commands/polyline_lines.md, section 8).
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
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
    const ON_PolylineCurve* pline() const
    {
        return doc.objects().empty() ? nullptr : ON_PolylineCurve::Cast(doc.objects().back().geometry.get());
    }
};
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
}  // namespace

TEST(polyline_1_open)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", ""});
    CHECK(!s.run.active());
    const auto* p = s.pline();
    CHECK(p && p->m_pline.Count() == 3);
    CHECK(p && p->m_pline[0] == ON_3dPoint(0, 0, 0) && p->m_pline[1] == ON_3dPoint(10, 0, 0) &&
          p->m_pline[2] == ON_3dPoint(10, 10, 0));
}

TEST(polyline_2_close)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", "0,10", "Close"});
    const auto* p = s.pline();
    CHECK(p && p->m_pline.Count() == 5 && p->IsClosed());
    CHECK(p && p->m_pline[4] == p->m_pline[0]);
}

TEST(polyline_close_needs_three_points)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "c"});
    CHECK(s.run.active() && s.doc.objects().empty());
}

TEST(polyline_3_undo_then_two_points_make_a_line)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Undo", "0,10", ""});
    const auto* l = s.doc.objects().empty() ? nullptr : ON_LineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(l && l->m_line.from == ON_3dPoint(0, 0, 0) && l->m_line.to == ON_3dPoint(0, 10, 0));
}

TEST(polyline_4_relative_to_previous_vertex)
{
    Session s;
    s.type({"Polyline", "0,0", "r10,0", "r0,5", ""});
    const auto* p = s.pline();
    CHECK(p && p->m_pline.Count() == 3 && p->m_pline[2] == ON_3dPoint(10, 5, 0));
}

TEST(polyline_5_repeated_point_is_refused)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,0", "5,5", ""});
    const auto* p = s.pline();
    CHECK(p && p->m_pline.Count() == 3);
}

TEST(polyline_6_cancel_makes_nothing)
{
    Session s;
    s.type({"Polyline", "0,0", ""});
    CHECK(!s.run.active() && s.doc.objects().empty() && !s.doc.canUndo());
    Session t;
    t.type({"Polyline", "0,0", "5,0", "5,5"});
    t.run.input(dn::Input::escape());
    CHECK(t.doc.objects().empty() && !t.doc.canUndo());
}

TEST(polyline_7_one_undo_step)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", "", "Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(polyline_8_lines_close)
{
    Session s;
    s.type({"Lines", "0,0", "10,0", "10,10", "Close"});
    CHECK(s.doc.objects().size() == 3);
    bool allLines = true;
    for (const auto& o : s.doc.objects()) allLines &= ON_LineCurve::Cast(o.geometry.get()) != nullptr;
    CHECK(allLines);
    const auto* last = ON_LineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(last && last->m_line.to == ON_3dPoint(0, 0, 0));
}

TEST(polyline_typed_length)
{
    Session s;
    s.type({"Polyline", "0,0", "7", "0,3", ""});
    const auto* l = s.doc.objects().empty() ? nullptr : ON_LineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(l && l->m_line.to == ON_3dPoint(0, 7, 0));
}

TEST(polyline_9_snaps_to_vertices_and_segment_midpoints)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", ""});
    dn::SnapSettings st;
    const auto end = dn::findSnap(s.doc, top, top(ON_3dPoint(10, 0, 0)) + ON_2dVector(3, -2), st);
    CHECK(end.kind == dn::SnapKind::End && end.point == ON_3dPoint(10, 0, 0));
    const auto mid = dn::findSnap(s.doc, top, top(ON_3dPoint(10, 5, 0)) + ON_2dVector(4, 1), st);
    CHECK(mid.kind == dn::SnapKind::Mid && mid.point == ON_3dPoint(10, 5, 0));
}

TEST(polyline_10_intersection_with_a_line)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", ""});
    s.doc.add(ON_LineCurve(ON_3dPoint(4, -3, 0), ON_3dPoint(14, 7, 0)));  // crosses both segments
    dn::SnapSettings st;
    const auto a = dn::findSnap(s.doc, top, top(ON_3dPoint(7, 0, 0)) + ON_2dVector(2, 3), st);
    CHECK(a.kind == dn::SnapKind::Int && a.point.DistanceTo(ON_3dPoint(7, 0, 0)) < 1e-9);
    const auto b = dn::findSnap(s.doc, top, top(ON_3dPoint(10, 3, 0)) + ON_2dVector(-3, 2), st);
    CHECK(b.kind == dn::SnapKind::Int && b.point.DistanceTo(ON_3dPoint(10, 3, 0)) < 1e-9);
}

TEST(polyline_11_saved_and_reopened)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", "0,10", "Close"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_pline.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* p = back.objects().empty() ? nullptr : ON_PolylineCurve::Cast(back.objects()[0].geometry.get());
    CHECK(p && p->m_pline.Count() == 5 && p->m_pline[2] == ON_3dPoint(10, 10, 0) && p->IsClosed());
    std::filesystem::remove(path);
}

TEST(polyline_12_preview)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0"});
    const auto pv = s.run.preview(ON_3dPoint(10, 4, 0));
    CHECK(pv.markers.size() == 2);
    CHECK(pv.shapes.size() == 1 && pv.shapes[0].size() == 3 && pv.shapes[0].back() == ON_3dPoint(10, 4, 0));
    CHECK(pv.readout == "4.00 mm");
}

TEST(polyline_snaps_to_its_own_points_and_segments)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10"});
    dn::SnapSettings st;
    const auto targets = s.run.snapTargets();
    // The first vertex of the polyline being drawn, though nothing is in the document yet.
    const auto first = dn::findSnap(s.doc, top, top(ON_3dPoint(0, 0, 0)) + ON_2dVector(3, 3), st, std::nullopt, targets);
    CHECK(first.kind == dn::SnapKind::End && first.point == ON_3dPoint(0, 0, 0));
    const auto mid = dn::findSnap(s.doc, top, top(ON_3dPoint(5, 0, 0)) + ON_2dVector(0, 4), st, std::nullopt, targets);
    CHECK(mid.kind == dn::SnapKind::Mid && mid.point == ON_3dPoint(5, 0, 0));
    CHECK(s.doc.objects().empty());
}

TEST(polyline_snapping_back_to_the_start_closes)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10"});
    s.run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));
    CHECK(!s.run.active());
    const auto* p = s.pline();
    CHECK(p && p->IsClosed() && p->m_pline.Count() == 4);
}

TEST(polyline_second_point_on_the_first_is_not_added)
{
    Session s;
    s.type({"Polyline", "0,0"});
    s.run.input(dn::Input::picked(ON_3dPoint(0, 0, 0)));  // e.g. snapped onto the start point
    CHECK(s.run.active() && s.run.snapTargets().size() == 1 && s.run.snapTargets()[0].size() == 1);
}
