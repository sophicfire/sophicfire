// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Control point editing (docs/commands/points_on.md, section 7).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveTools.h"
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
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
    std::vector<ON_3dPoint> pts(dn::ObjectId id) const { return dn::controlPoints(*geo(id)); }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
dn::ObjectId addCurve(Session& s)
{
    return s.doc.add(*dn::curveFromControlPoints({P(0, 0), P(5, 10), P(10, 0), P(15, 10)}, 3, false));
}
}  // namespace

TEST(points_1_points_on)
{
    Session s;
    const auto c = addCurve(s);
    s.doc.setSelection({c});
    s.type({"PointsOn"});
    CHECK(!s.run.active() && s.doc.pointsOn(c) && s.doc.selected().empty());
    CHECK(s.pts(c).size() == 4 && dn::controlPolygon(*s.geo(c)).size() == 4);
    // Picking: a click near a control point picks it.
    const auto r = dn::pickControlPoint(s.doc, top, top(P(5, 10)) + ON_2dVector(2, 2), 6);
    CHECK(r && r.id == c && r.index == 1);
}

TEST(points_2_move_one_point)
{
    Session s;
    const auto c = addCurve(s);
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 1);
    s.type({"Move", "0,0", "0,5"});
    CHECK(!s.run.active());
    const auto p = s.pts(c);
    CHECK(near(p[0], P(0, 0)) && near(p[1], P(5, 15)) && near(p[2], P(10, 0)) && near(p[3], P(15, 10)));
    const auto* n = ON_NurbsCurve::Cast(s.geo(c));
    CHECK(n && n->Degree() == 3);
    CHECK(s.doc.isPointSelected(c, 1));  // the point stays selected for the next move
}

TEST(points_3_rotate_two_points_from_a_box)
{
    Session s;
    const auto c = addCurve(s);
    s.doc.setPointsOn(c, true);
    for (const auto& r : dn::pickControlPointsInRect(s.doc, top, top(P(-1, -1)), top(P(6, 11)))) s.doc.selectPoint(r.id, r.index);
    CHECK(s.doc.selectedPoints().at(c).size() == 2);
    s.type({"Rotate", "0,0", "90"});
    const auto p = s.pts(c);
    CHECK(near(p[0], P(0, 0)) && near(p[1], P(-10, 5)) && near(p[2], P(10, 0)));
}

TEST(points_4_undo_a_move)
{
    Session s;
    const auto c = addCurve(s);
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 2);
    s.type({"Move", "0,0", "1,1", "Undo"});
    CHECK(near(s.pts(c)[2], P(10, 0)) && s.doc.pointsOn(c));
}

TEST(points_5_line_stays_a_line)
{
    Session s;
    const auto l = s.doc.add(ON_LineCurve(P(0, 0), P(10, 0)));
    s.doc.setPointsOn(l, true);
    s.doc.selectPoint(l, 1);
    s.type({"Move", "0,0", "0,3"});
    const auto* line = ON_LineCurve::Cast(s.geo(l));
    CHECK(line && near(line->m_line.from, P(0, 0)) && near(line->m_line.to, P(10, 3)));
}

TEST(points_6_rectangle_has_four_points)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    const auto r = s.doc.objects().back().id;
    s.doc.setPointsOn(r, true);
    CHECK(s.pts(r).size() == 4);
    s.doc.selectPoint(r, 0);
    s.type({"Move", "0,0", "-1,-1"});
    const auto* pl = ON_PolylineCurve::Cast(s.geo(r));
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 5 && near(pl->m_pline[0], P(-1, -1)) && near(pl->m_pline[4], P(-1, -1)));
}

TEST(points_7_circle_becomes_nurbs)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    s.doc.clearSelection();  // batch 27B: the new circle is selected; only its point is moved here
    s.doc.setPointsOn(c, true);
    const auto before = s.pts(c);
    CHECK(before.size() == 8);  // the circle's 9 NURBS control points, first and last being one
    s.doc.selectPoint(c, 2);
    s.type({"Move", "0,0", "0,3"});
    const auto* n = ON_NurbsCurve::Cast(s.geo(c));
    CHECK(n && n->IsRational() && n->IsClosed());
    const auto after = s.pts(c);
    for (size_t i = 0; i < before.size(); ++i)
        CHECK(i == 2 ? near(after[i], before[i] + ON_3dVector(0, 3, 0)) : near(after[i], before[i]));
}

TEST(points_8_points_off)
{
    Session s;
    const auto c = addCurve(s);
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 0);
    s.type({"PointsOff"});
    CHECK(!s.doc.pointsOn(c) && !s.doc.hasSelectedPoints() && !s.doc.anyPointsOn());
}

TEST(points_9_point_snap)
{
    Session s;
    const auto c = addCurve(s);
    dn::SnapSettings st;
    st.on = {dn::SnapKind::Point};
    CHECK(!dn::findSnap(s.doc, top, top(P(5, 10)), st));  // points off: nothing
    s.doc.setPointsOn(c, true);
    const auto r = dn::findSnap(s.doc, top, top(P(5, 10)) + ON_2dVector(2, -1), st);
    CHECK(r.kind == dn::SnapKind::Point && near(r.point, P(5, 10)));
    CHECK(dn::snapImplemented(dn::SnapKind::Point));
}

TEST(points_10_whole_objects_still_move_whole)
{
    Session s;
    const auto c = addCurve(s), d = addCurve(s);
    s.doc.setPointsOn(c, true);
    s.doc.selectPoint(c, 0);
    s.doc.select(d);  // a selected object moves whole, a point only its point
    s.type({"Move", "0,0", "1,0"});
    CHECK(near(s.pts(c)[0], P(1, 0)) && near(s.pts(c)[1], P(5, 10)));
    CHECK(near(s.pts(d)[0], P(1, 0)) && near(s.pts(d)[1], P(6, 10)));
}

TEST(points_11_saved_and_reopened)
{
    Session s;
    const auto c = addCurve(s);
    s.type({"Circle", "20,0", "5"});
    const auto ci = s.doc.objects().back().id;
    s.doc.setPointsOn(c, true);
    s.doc.setPointsOn(ci, true);
    s.doc.selectPoint(c, 1);
    s.doc.selectPoint(ci, 3);
    s.type({"Move", "0,0", "2,2"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_points.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 2 && !back.anyPointsOn());
    for (const auto& o : back.objects()) CHECK(o.geometry->IsValid());
    std::filesystem::remove(path);
}

TEST(points_12_menu_names)
{
    Session s;
    CHECK(s.run.start("PointsOn") && s.run.active());
    s.run.input(dn::Input::escape());
    CHECK(s.run.start("PointsOff") && !s.run.active());
}
