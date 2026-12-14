// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Divide (docs/commands/divide.md).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId select(const ON_Geometry& g)
    {
        const auto id = doc.add(g);
        doc.setSelection({id});
        return id;
    }
    std::vector<ON_3dPoint> points() const
    {
        std::vector<ON_3dPoint> v;
        for (const auto& o : doc.objects())
            if (const auto* p = ON_Point::Cast(o.geometry.get())) v.push_back(p->point);
        return v;
    }
    std::vector<const ON_Curve*> curves() const
    {
        std::vector<const ON_Curve*> v;
        for (const auto& o : doc.objects())
            if (const auto* c = ON_Curve::Cast(o.geometry.get())) v.push_back(c);
        return v;
    }
};
bool same(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-7) { return a.DistanceTo(b) < tol; }
bool xs(const std::vector<ON_3dPoint>& pts, std::initializer_list<double> want)
{
    if (pts.size() != want.size()) return false;
    size_t i = 0;
    for (double x : want)
        if (!same(pts[i++], P(x, 0))) return false;
    return true;
}
}  // namespace

TEST(divide_1_line)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Divide", "5"});
    CHECK(!s.run.active() && xs(s.points(), {0, 2, 4, 6, 8, 10}));
    CHECK(s.doc.selected().size() == 6);  // the new points are selected
}

TEST(divide_2_circle_quadrants)
{
    Session s;
    s.select(ON_ArcCurve(ON_Circle(ON_xy_plane, 5)));
    s.type({"Divide", "4"});
    const auto pts = s.points();
    CHECK(pts.size() == 4);
    if (pts.size() == 4)
        CHECK(same(pts[0], P(5, 0)) && same(pts[1], P(0, 5)) && same(pts[2], P(-5, 0)) && same(pts[3], P(0, -5)));
}

TEST(divide_3_freeform_equal_lengths)
{
    Session s;
    ON_3dPoint cv[] = {P(0, 0), P(2, 8), P(9, -3), P(14, 6), P(20, 1)};
    ON_NurbsCurve c;
    c.CreateClampedUniformNurbs(3, 4, 5, cv);
    s.select(c);
    s.type({"Divide", "8"});
    const auto pts = s.points();
    CHECK(pts.size() == 9);
    std::vector<double> ts;
    for (const auto& p : pts) ts.push_back(dn::closestParameter(c, p));
    const double whole = dn::arcLength(c, c.Domain().Min(), c.Domain().Max());
    bool equal = ts.size() == 9;
    for (size_t i = 1; equal && i < ts.size(); ++i)
        equal = std::abs(dn::arcLength(c, ts[i - 1], ts[i]) - whole / 8) <= 1e-3 * whole / 8;
    CHECK(equal);
}

TEST(divide_4_by_length)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Divide", "Length", "3"});
    CHECK(!s.run.active() && xs(s.points(), {0, 3, 6, 9}));
}

TEST(divide_5_mark_ends_no)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Divide", "MarkEnds", "5"});
    CHECK(xs(s.points(), {2, 4, 6, 8}));
}

TEST(divide_6_polyline_corner)
{
    Session s;
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(10, 0), P(10, 10)}) pl.Append(p);
    s.select(ON_PolylineCurve(pl));
    s.type({"Divide", "4"});
    const auto pts = s.points();
    CHECK(pts.size() == 5 && same(pts[2], P(10, 0)) && same(pts[1], P(5, 0)) && same(pts[3], P(10, 5)));
}

TEST(divide_7_two_curves)
{
    Session s;
    const auto a = s.doc.add(ON_LineCurve(P(0, 0), P(9, 0)));
    const auto b = s.doc.add(ON_LineCurve(P(0, 5), P(0, 11)));
    s.doc.setSelection({a, b});
    s.type({"Divide", "3"});
    CHECK(s.points().size() == 8);
}

TEST(divide_8_rejects)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Divide", "0"});
    CHECK(s.run.active() && s.points().empty());
    s.type({"2.5"});
    CHECK(s.run.active() && s.points().empty());
    s.type({"Length", "-1"});
    CHECK(s.run.active() && s.points().empty());
    s.type({"11"});
    CHECK(s.run.active() && s.said.find("longer than the curve") != std::string::npos);
    s.type({"Number", ""});  // Enter: the default (4 the first time... or what was kept)
    CHECK(!s.run.active() && !s.points().empty());
}

TEST(divide_9_undo_and_remembered_count)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(12, 0)));
    s.type({"Divide", "6"});
    CHECK(s.points().size() == 7);
    s.type({"Undo"});
    CHECK(s.points().empty());
    s.type({"SelAll", "Divide", ""});  // Enter: 6 again
    CHECK(s.points().size() == 7);
}

TEST(divide_10_segments)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.run.start("Divide", "Segments");
    s.type({"3"});
    const auto cs = s.curves();
    CHECK(!s.run.active() && cs.size() == 3 && s.points().empty());
    bool ok = cs.size() == 3;
    for (const auto* c : cs) ok = ok && std::abs(dn::arcLength(*c, c->Domain().Min(), c->Domain().Max()) - 10.0 / 3) < 1e-9;
    CHECK(ok);
    CHECK(s.doc.selected().size() == 3);
    s.type({"Undo"});
    CHECK(s.curves().size() == 1);
    // A closed curve: a circle in 4 makes 4 quarter arcs.
    Session t;
    t.select(ON_ArcCurve(ON_Circle(ON_xy_plane, 5)));
    t.run.start("Divide", "Segments");
    t.type({"4"});
    CHECK(t.curves().size() == 4);
}

TEST(divide_11_file)
{
    Session s;
    s.select(ON_LineCurve(P(0, 0), P(10, 0)));
    s.type({"Divide", "5"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_divide.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    int n = 0;
    for (const auto& o : back.objects()) n += ON_Point::Cast(o.geometry.get()) != nullptr;
    CHECK(n == 6);
    std::filesystem::remove(path);
}
