// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ArrayCrv (docs/commands/array_crv.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-3) { return a.DistanceTo(b) < tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    // Array `objects` along `path` picked near `at`, with these typed after the pick, then Enter if still asking
    // (a number typed at the prompt makes the array at once, batch 28B).
    void array(const std::vector<dn::ObjectId>& objects, dn::ObjectId path, const ON_3dPoint& at,
               std::initializer_list<const char*> typed, bool enter = true)
    {
        doc.setSelection(objects);
        run.typed("ArrayCrv");
        run.input(dn::Input::pickedCurve(path, at));
        for (const char* t : typed) run.typed(t);
        if (enter && run.active()) run.typed("");
    }
    // The line objects other than `except`, as (start, end), in the order made.
    std::vector<ON_Line> lines(dn::ObjectId except) const
    {
        std::vector<ON_Line> out;
        for (const auto& o : doc.objects()) {
            if (o.id == except) continue;
            if (const auto* c = ON_LineCurve::Cast(o.geometry.get())) out.push_back(c->m_line);
            else if (const auto* n = ON_Curve::Cast(o.geometry.get()); n && o.geometry->ObjectType() == ON::curve_object)
                out.push_back(ON_Line(n->PointAtStart(), n->PointAtEnd()));
        }
        return out;
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> out;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) out.push_back(p->point);
        return out;
    }
};
}  // namespace

TEST(array_crv_1_line)
{
    Session s;
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto obj = s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 0, 3)));
    s.array({obj}, path, P(1, 0), {"5"});
    CHECK(!s.run.active() && s.said == "4 copies made.");
    const auto l = s.lines(path);
    CHECK(l.size() == 5);
    for (size_t i = 0; i < l.size() && i < 5; ++i) CHECK(near(l[i].from, P(10.0 * double(i), 0)) && near(l[i].to, P(10.0 * double(i), 0, 3)));
    CHECK(s.doc.selected().size() == 5);
}

TEST(array_crv_2_3_semicircle_freeform_and_none)
{
    for (const char* orient : {"Freeform", "None"}) {
        Session s;
        // Radius 20 about the origin, from (20, 0) counterclockwise to (-20, 0); a short line along its start direction.
        const auto path = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 20.0), ON_Interval(0, ON_PI))));
        const auto obj = s.doc.add(ON_LineCurve(P(20, 0), P(20, 2)));
        if (std::string(orient) == "Freeform") s.array({obj}, path, P(20, 0), {"5"});
        else s.array({obj}, path, P(20, 0), {"None", "5"});
        const auto l = s.lines(path);
        CHECK(l.size() == 5);
        if (l.size() != 5) continue;
        // The middle one at the top of the arc.
        CHECK(near(l[2].from, P(0, 20)));
        if (std::string(orient) == "Freeform") CHECK(near(l[2].to, P(-2, 20)));  // turned with the curve
        else CHECK(near(l[2].to, P(0, 22)));                                       // not turned
        // Evenly along the arc: 45 degrees apart.
        CHECK(near(l[1].from, P(20 * std::cos(ON_PI / 4), 20 * std::sin(ON_PI / 4))));
    }
}

TEST(array_crv_4_5_roadlike_stays_upright)
{
    // A curve rising and turning in space; a vertical post at its start.
    ON_3dPointArray cv;
    cv.Append(P(0, 0, 0));
    cv.Append(P(15, 0, 10));
    cv.Append(P(25, 15, 0));
    cv.Append(P(25, 30, 8));
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, 4, cv.Count(), cv.Array());
    for (const char* orient : {"Roadlike", "Freeform"}) {
        Session s;
        const auto path = s.doc.add(c);
        const auto post = s.doc.add(ON_LineCurve(P(0, 0, 0), P(0, 0, 5)));
        s.array({post}, path, P(0, 0, 0), {orient, "6"});
        const auto l = s.lines(path);
        CHECK(l.size() == 6);
        bool allUpright = true;
        for (const auto& line : l) {
            ON_3dVector d = line.Direction();
            d.Unitize();
            allUpright = allUpright && std::abs(d.z - 1) < 1e-6;
            CHECK(std::abs(line.Length() - 5) < 1e-6);
            // Each sits on the curve.
            CHECK(line.from.DistanceTo(c.PointAt(dn::closestParameter(c, line.from))) < 1e-3);
        }
        if (std::string(orient) == "Roadlike") CHECK(allUpright);
        else CHECK(!allUpright);  // leans with the slope
    }
}

TEST(array_crv_6_full_circle)
{
    Session s;
    const auto path = s.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 10.0)));
    const auto pt = s.doc.add(ON_Point(P(10, 0)));
    s.array({pt}, path, P(10, 0), {"6"});
    const auto p = s.points();
    CHECK(p.size() == 6);
    for (size_t i = 0; i < p.size(); ++i) {
        const double a = ON_PI / 3 * double(i);
        CHECK(near(p[i], P(10 * std::cos(a), 10 * std::sin(a))));
    }
}

TEST(array_crv_7_distance)
{
    Session s;
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(35, 0)));
    const auto pt = s.doc.add(ON_Point(P(0, 0)));
    s.array({pt}, path, P(0, 0), {"Distance", "10"});
    const auto p = s.points();
    CHECK(p.size() == 4);
    for (size_t i = 0; i < p.size(); ++i) CHECK(near(p[i], P(10.0 * double(i), 0)));
}

TEST(array_crv_8_9_offset_and_other_end)
{
    Session s;
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto pt = s.doc.add(ON_Point(P(0, 5)));
    s.array({pt}, path, P(0, 0), {"3"});
    auto p = s.points();
    CHECK(p.size() == 3 && near(p[1], P(20, 5)) && near(p[2], P(40, 5)));
    // On an arc, to the outside of it: stays outside, at the same distance.
    Session t;
    const auto arc = t.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 20.0), ON_Interval(0, ON_PI))));
    const auto q = t.doc.add(ON_Point(P(25, 0)));
    t.array({q}, arc, P(20, 0), {"5"});
    for (const auto& x : t.points()) CHECK(std::abs(ON_3dVector(x).Length() - 25) < 1e-3);
    // Picked near the far end: from there.
    Session u;
    const auto path2 = u.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto r = u.doc.add(ON_Point(P(40, 0)));
    u.array({r}, path2, P(39, 0), {"3"});
    p = u.points();
    CHECK(p.size() == 3 && near(p[1], P(20, 0)) && near(p[2], P(0, 0)));
}

TEST(array_crv_10_helix_does_not_flip)
{
    // A helix of radius 10 rising 4 a turn, three turns; a short line square to the curve at its start.
    ON_3dPointArray pts;
    for (int i = 0; i <= 72; ++i) {
        const double a = ON_PI * 2 * 3 * i / 72;
        pts.Append(P(10 * std::cos(a), 10 * std::sin(a), 12.0 * i / 72));
    }
    ON_NurbsCurve h;
    h.CreateClampedUniformNurbs(3, 4, pts.Count(), pts.Array());
    Session s;
    const auto path = s.doc.add(h);
    const ON_3dPoint start = h.PointAtStart();
    const auto obj = s.doc.add(ON_LineCurve(start, start + ON_3dVector(0, 0, 2)));
    s.array({obj}, path, start, {"40"});
    const auto l = s.lines(path);
    CHECK(l.size() == 40);
    for (size_t i = 1; i < l.size(); ++i) {
        ON_3dVector a = l[i - 1].Direction(), b = l[i].Direction();
        a.Unitize();
        b.Unitize();
        CHECK(a * b > 0.8);
    }
}

TEST(array_crv_11_refusals_undo_and_memory)
{
    Session s;
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto pt = s.doc.add(ON_Point(P(0, 0)));
    // Count 1 and distance 0 refused; Esc makes nothing.
    s.array({pt}, path, P(0, 0), {"1"}, false);
    CHECK(s.run.active() && s.said.find("whole number") != std::string::npos);
    s.run.typed("Distance");
    s.run.typed("0");
    CHECK(s.run.active() && s.said.find("more than 0") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
    // Made, then one undo takes all the copies away.
    s.array({pt}, path, P(0, 0), {"7"});
    CHECK(s.doc.objects().size() == 8);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 2);
    // The count is remembered.
    s.array({pt}, path, P(0, 0), {});
    CHECK(s.doc.objects().size() == 8);
    // Written and read back.
    const char* keep = std::getenv("DNURBS_ARRAY_CRV_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_array_crv.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == 8);
    if (!keep) std::filesystem::remove(file);
}

TEST(array_crv_12_solids_to_file)
{
    // Boxes along a semicircle (Freeform), posts along a rising curve (Roadlike), boxes along a helix (Freeform).
    auto box = [](const ON_3dPoint& c, double a, double h) {
        ON_Polyline pl;
        for (const auto& p : {P(c.x - a, c.y - a, c.z), P(c.x + a, c.y - a, c.z), P(c.x + a, c.y + a, c.z), P(c.x - a, c.y + a, c.z), P(c.x - a, c.y - a, c.z)})
            pl.Append(p);
        std::string why;
        return dn::extrudeCurve(ON_PolylineCurve(pl), ON_3dVector(0, 0, h), true, 0.001, why);
    };
    Session s;
    const auto arc = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 20.0), ON_Interval(0, ON_PI))));
    const auto b1 = s.doc.add(*box(P(20, 0), 1, 2));
    s.array({b1}, arc, P(20, 0), {"7"});
    ON_3dPointArray cv;
    for (const auto& p : {P(40, 0, 0), P(55, 0, 10), P(65, 15, 0), P(65, 30, 8)}) cv.Append(p);
    ON_NurbsCurve rise;
    rise.CreateClampedUniformNurbs(3, 4, cv.Count(), cv.Array());
    const auto road = s.doc.add(rise);
    const auto post = s.doc.add(*box(P(40, 0), 0.5, 6));
    s.array({post}, road, P(40, 0), {"Roadlike", "8"});
    ON_3dPointArray hp;
    for (int i = 0; i <= 48; ++i) {
        const double a = ON_PI * 2 * 2 * i / 48;
        hp.Append(P(100 + 10 * std::cos(a), 10 * std::sin(a), 10.0 * i / 48));
    }
    ON_NurbsCurve h;
    h.CreateClampedUniformNurbs(3, 4, hp.Count(), hp.Array());
    const auto helix = s.doc.add(h);
    const auto b3 = s.doc.add(*box(h.PointAtStart(), 1, 1));
    s.array({b3}, helix, h.PointAtStart(), {"Orientation", "Orientation", "Orientation", "24"});  // round to Freeform again
    CHECK(s.doc.objects().size() == 3 + 7 + 8 + 24);
    const char* keep = std::getenv("DNURBS_ARRAY_CRV_SOLIDS_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_array_crv_solids.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file) && back.objects().size() == s.doc.objects().size());
    if (!keep) std::filesystem::remove(file);
}

TEST(array_crv_28b_number_makes_at_once)
{
    // Batch 28B (docs/commands/mcp_ai_followups.md, row 8): a number at "Number of items" makes the array, no Enter.
    Session s;
    const auto path = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto pt = s.doc.add(ON_Point(P(0, 0)));
    s.array({pt}, path, P(0, 0), {"Roadlike", "5"}, false);
    CHECK(!s.run.active() && s.said == "4 copies made." && s.doc.objects().size() == 6);
    // Items (or Items=) only sets the count and keeps the preview; Enter makes it.
    Session t;
    const auto path2 = t.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto q = t.doc.add(ON_Point(P(0, 0)));
    t.array({q}, path2, P(0, 0), {"Items", "3"}, false);
    CHECK(t.run.active() && t.doc.objects().size() == 2);
    t.run.typed("");
    CHECK(!t.run.active() && t.doc.objects().size() == 4);
    // Spacing by distance: a number typed is the distance and makes it at once.
    Session u;
    const auto path3 = u.doc.add(ON_LineCurve(P(0, 0), P(35, 0)));
    const auto r = u.doc.add(ON_Point(P(0, 0)));
    u.array({r}, path3, P(0, 0), {"Distance", "5", "10"}, false);
    CHECK(!u.run.active() && u.points().size() == 4);
    // A refused count still asks.
    Session v;
    const auto path4 = v.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    const auto w = v.doc.add(ON_Point(P(0, 0)));
    v.array({w}, path4, P(0, 0), {"1"}, false);
    CHECK(v.run.active() && v.doc.objects().size() == 2);
    v.run.input(dn::Input::escape());
}
