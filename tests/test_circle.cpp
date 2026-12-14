// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Circle (docs/commands/circle.md, section 8) and the snaps that circles bring.
#include <cmath>
#include <filesystem>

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
    const ON_ArcCurve* circle() const
    {
        return doc.objects().empty() ? nullptr : ON_ArcCurve::Cast(doc.objects().back().geometry.get());
    }
};
const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(100 + 10 * p.x, 100 - 10 * p.y); };
ON_2dPoint screen(double x, double y) { return top(ON_3dPoint(x, y, 0)); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool isCircle(const ON_ArcCurve* c, const ON_3dPoint& center, double r)
{
    return c && c->IsCircle() && near(c->m_arc.Center(), center) && std::abs(c->m_arc.Radius() - r) <= 1e-9;
}
dn::SnapSettings all()
{
    dn::SnapSettings s;
    s.on = {dn::SnapKind::End, dn::SnapKind::Mid, dn::SnapKind::Int, dn::SnapKind::Near,
            dn::SnapKind::Cen, dn::SnapKind::Quad, dn::SnapKind::Tan, dn::SnapKind::Perp};
    return s;
}
}  // namespace

TEST(circle_1_center_radius)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    CHECK(!s.run.active());
    const auto* c = s.circle();
    CHECK(isCircle(c, ON_3dPoint(0, 0, 0), 5));
    CHECK(c && c->m_arc.plane.zaxis == ON_3dVector(0, 0, 1));
}

TEST(circle_2_diameter)
{
    Session s;
    s.type({"Circle", "0,0", "Diameter", "10"});
    CHECK(isCircle(s.circle(), ON_3dPoint(0, 0, 0), 5));
}

TEST(circle_3_radius_from_point)
{
    Session s;
    s.type({"Circle", "0,0", "3,4"});
    CHECK(isCircle(s.circle(), ON_3dPoint(0, 0, 0), 5));
}

TEST(circle_4_two_points)
{
    Session s;
    s.type({"Circle", "2Point", "0,0", "10,0"});
    CHECK(isCircle(s.circle(), ON_3dPoint(5, 0, 0), 5));
}

TEST(circle_5_three_points)
{
    Session s;
    s.type({"Circle", "3Point", "5,0", "0,5", "-5,0"});
    CHECK(isCircle(s.circle(), ON_3dPoint(0, 0, 0), 5));
}

TEST(circle_6_degenerate_rejected)
{
    Session s;
    s.type({"Circle", "3Point", "0,0", "1,1", "2,2"});
    CHECK(s.run.active() && s.doc.objects().empty());
    Session z;
    z.type({"Circle", "0,0", "0"});
    CHECK(z.run.active() && z.doc.objects().empty());
    z.type({"0,0"});
    CHECK(z.run.active() && z.doc.objects().empty());
}

TEST(circle_7_vertical)
{
    Session s;
    s.type({"Circle", "Vertical", "0,0", "0,0,5"});
    const auto* c = s.circle();
    CHECK(isCircle(c, ON_3dPoint(0, 0, 0), 5));
    CHECK(c && std::abs(c->m_arc.plane.zaxis * ON_3dVector(0, 0, 1)) < 1e-12);  // upright
}

TEST(circle_8_escape_and_undo)
{
    Session s;
    s.type({"Circle", "0,0"});
    s.run.input(dn::Input::escape());
    CHECK(s.doc.objects().empty() && !s.doc.canUndo());
    s.type({"Circle", "0,0", "5"});
    CHECK(s.doc.objects().size() == 1);
    s.type({"Undo"});
    CHECK(s.doc.objects().empty());
}

TEST(circle_9_cen_quad_near)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    auto st = all();
    // On the circle at 45 degrees: no quadrant close by, so the center wins.
    const ON_3dPoint at45(5 / std::sqrt(2.0), 5 / std::sqrt(2.0), 0);
    auto r = dn::findSnap(s.doc, top, top(at45) + ON_2dVector(1, 0), st);
    CHECK(r.kind == dn::SnapKind::Cen && near(r.point, ON_3dPoint(0, 0, 0)));
    // Right next to a quadrant point.
    r = dn::findSnap(s.doc, top, screen(5, 0) + ON_2dVector(2, 1), st);
    CHECK(r.kind == dn::SnapKind::Quad && near(r.point, ON_3dPoint(5, 0, 0)));
    r = dn::findSnap(s.doc, top, screen(0, -5) + ON_2dVector(1, 1), st);
    CHECK(r.kind == dn::SnapKind::Quad && near(r.point, ON_3dPoint(0, -5, 0)));
    // With only Near on: the point lies exactly on the circle.
    dn::SnapSettings nearOnly;
    nearOnly.on = {dn::SnapKind::Near};
    r = dn::findSnap(s.doc, top, top(at45) + ON_2dVector(2, 0), nearOnly);
    CHECK(r.kind == dn::SnapKind::Near && std::abs(r.point.DistanceTo(ON_3dPoint(0, 0, 0)) - 5) < 1e-9);
    // A full circle has no End or Mid.
    dn::SnapSettings endMid;
    endMid.on = {dn::SnapKind::End, dn::SnapKind::Mid};
    CHECK(!dn::findSnap(s.doc, top, screen(5, 0), endMid));
}

TEST(circle_10_tangent_from_a_point)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    auto st = all();
    const ON_3dPoint from(10, 0, 0);
    // Tangent points from (10,0): x = 2.5, y = +-sqrt(25 - 6.25).
    const ON_3dPoint expect(2.5, std::sqrt(18.75), 0);
    const auto r = dn::findSnap(s.doc, top, top(expect) + ON_2dVector(1, -1), st, from);
    CHECK(r.kind == dn::SnapKind::Tan);
    CHECK(std::abs((r.point - ON_3dPoint(0, 0, 0)) * (from - r.point)) < 1e-9);  // a right angle
    CHECK(near(r.point, expect));
    // Perp from (10,0): the nearest foot is (5,0) - shared with the quadrant, both exact.
    dn::SnapSettings perp;
    perp.on = {dn::SnapKind::Perp};
    const auto p = dn::findSnap(s.doc, top, screen(-5, 0) + ON_2dVector(2, 0), perp, from);
    CHECK(p.kind == dn::SnapKind::Perp && near(p.point, ON_3dPoint(-5, 0, 0)));
}

TEST(circle_11_intersections)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    s.doc.add(ON_LineCurve(ON_3dPoint(-10, 0, 0), ON_3dPoint(10, 0, 0)));
    dn::SnapSettings st;
    st.on = {dn::SnapKind::Int};
    auto r = dn::findSnap(s.doc, top, screen(5, 0) + ON_2dVector(3, 3), st);
    CHECK(r.kind == dn::SnapKind::Int && near(r.point, ON_3dPoint(5, 0, 0)));
    r = dn::findSnap(s.doc, top, screen(-5, 0) + ON_2dVector(-3, 3), st);
    CHECK(r.kind == dn::SnapKind::Int && near(r.point, ON_3dPoint(-5, 0, 0)));
    // Two circles of radius 5, centers 6 apart: meet at (3, +-4).
    s.type({"Circle", "6,0", "5"});
    r = dn::findSnap(s.doc, top, screen(3, 4) + ON_2dVector(2, 2), st);
    CHECK(r.kind == dn::SnapKind::Int && near(r.point, ON_3dPoint(3, 4, 0)));
}

TEST(circle_12_picking)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const dn::ObjectId id = s.doc.objects().back().id;
    CHECK(dn::pickNearest(s.doc, top, screen(0, 5) + ON_2dVector(0, 3), 6) == id);
    CHECK(dn::pickNearest(s.doc, top, screen(0, 0), 6) == 0);
    // Window selection needs the whole circle; crossing just the rim.
    CHECK(dn::pickInRect(s.doc, top, screen(-6, -6), screen(6, 6), false).size() == 1);
    CHECK(dn::pickInRect(s.doc, top, screen(-6, -6), screen(0, 6), false).empty());
    CHECK(dn::pickInRect(s.doc, top, screen(4, -1), screen(6, 1), true).size() == 1);
}

TEST(circle_13_saved_and_reopened)
{
    Session s;
    s.type({"Circle", "1.5,-2", "3.25"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_circle.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* c = back.objects().empty() ? nullptr : ON_ArcCurve::Cast(back.objects()[0].geometry.get());
    CHECK(isCircle(c, ON_3dPoint(1.5, -2, 0), 3.25));
    std::filesystem::remove(path);
}

TEST(circle_14_preview)
{
    Session s;
    s.type({"Circle", "0,0"});
    const auto pv = s.run.preview(ON_3dPoint(3, 4, 0));
    CHECK(pv.markers.size() == 1 && pv.shapes.size() == 1 && pv.guides.size() == 1);
    CHECK(pv.readout == "R 5.00 mm");
    bool onCircle = !pv.shapes.empty();
    for (const ON_3dPoint& p : pv.shapes.empty() ? dn::PreviewPolyline{} : pv.shapes[0])
        onCircle = onCircle && std::abs(p.DistanceTo(ON_3dPoint(0, 0, 0)) - 5) < 1e-9;
    CHECK(onCircle);
}

TEST(circle_scale2d_out_of_plane_becomes_nurbs)
{
    Session s;
    s.type({"Circle", "Vertical", "0,0", "5,0"});
    s.doc.setSelection({s.doc.objects().back().id});
    s.type({"Scale2D", "0,0,0", "2"});
    const auto* g = s.doc.objects().back().geometry.get();
    CHECK(ON_NurbsCurve::Cast(g) != nullptr);
    // The x extent doubled, the height did not.
    ON_BoundingBox bb = g->BoundingBox();
    CHECK(std::abs(bb.m_max.x - 10) < 1e-9 && std::abs(bb.m_max.z - 5) < 1e-9);
}

TEST(circle_toolbar_variants)
{
    // The Circle flyout's buttons start Circle with these options (docs/commands/circle.md, section 10).
    {
        Session s;  // "Diameter": the two ends of a diameter
        s.run.start("Circle", "Diameter");
        s.type({"0,0", "10,0"});
        CHECK(isCircle(s.circle(), ON_3dPoint(5, 0, 0), 5));
    }
    {
        Session s;  // "3Point"
        s.run.start("Circle", "3Point");
        s.type({"5,0", "0,5", "-5,0"});
        CHECK(isCircle(s.circle(), ON_3dPoint(0, 0, 0), 5));
    }
    {
        Session s;  // upright, centre and radius
        s.run.start("Circle", "Vertical to CPlane: center, radius");
        s.type({"0,0", "0,0,5"});
        const auto* c = s.circle();
        CHECK(isCircle(c, ON_3dPoint(0, 0, 0), 5) && c && std::abs(c->m_arc.plane.zaxis.z) < 1e-9);
    }
    {
        Session s;  // upright, by a diameter in the construction plane
        s.run.start("Circle", "Vertical to CPlane: diameter");
        s.type({"0,0", "10,0"});
        const auto* c = s.circle();
        CHECK(isCircle(c, ON_3dPoint(5, 0, 0), 5) && c && std::abs(c->m_arc.plane.zaxis.z) < 1e-9);
    }
}
