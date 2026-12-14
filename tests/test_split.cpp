// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Split (docs/commands/split.md, section 6).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(double x0, double y0, double x1, double y1)
    {
        return doc.add(ON_LineCurve(ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y1, 0)));
    }
    // Split `targets` with `cutters` (none: Enter alone).
    void split(std::vector<dn::ObjectId> targets, std::vector<dn::ObjectId> cutters)
    {
        doc.setSelection(targets);
        type({"Split"});
        doc.setSelection(cutters);
        type({""});
    }
    template <class T> int count() const
    {
        int n = 0;
        for (const auto& o : doc.objects()) n += T::Cast(o.geometry.get()) ? 1 : 0;
        return n;
    }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
}  // namespace

TEST(split_1_line_at_one_cutter)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), v = s.line(0, -10, 0, 10);
    s.split({h}, {v});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);
    const auto* a = ON_LineCurve::Cast(s.geo(h));
    CHECK(a && near(a->m_line.from, P(-10, 0)) && near(a->m_line.to, P(0, 0)));
    const auto* b = ON_LineCurve::Cast(s.doc.objects().back().geometry.get());
    CHECK(b && near(b->m_line.from, P(0, 0)) && near(b->m_line.to, P(10, 0)));
    CHECK(s.doc.selected().size() == 2 && !s.doc.isSelected(v));
}

TEST(split_2_line_at_two_cutters)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), a = s.line(-5, -5, -5, 5), b = s.line(5, -5, 5, 5);
    s.split({h}, {a, b});
    CHECK(s.doc.objects().size() == 5 && s.doc.selected().size() == 3);
}

TEST(split_3_circle_into_two_arcs)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    const auto h = s.line(-10, 0, 10, 0);
    s.split({c}, {h});
    int halves = 0;
    for (const auto& o : s.doc.objects())
        if (const auto* a = ON_ArcCurve::Cast(o.geometry.get()))
            halves += (!a->IsCircle() && std::abs(a->m_arc.AngleDegrees() - 180) < 1e-9) ? 1 : 0;
    CHECK(halves == 2);
}

TEST(split_4_closed_curve_cut_once_moves_its_start)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    const auto t = s.line(-10, 5, 10, 5);  // touches the top
    s.split({c}, {t});
    const auto* a = ON_ArcCurve::Cast(s.geo(c));
    CHECK(a && a->IsCircle() && near(a->PointAtStart(), P(0, 5)) && near(a->PointAtEnd(), P(0, 5)));
    CHECK(s.doc.objects().size() == 2);
    // A closed polyline cut once: it starts at the cut, still closed.
    Session r;
    r.type({"Rectangle", "0,0", "10,6"});
    const auto rect = r.doc.objects().back().id;
    const auto cut = r.line(5, -2, 5, 0);  // touches the bottom edge only
    r.split({rect}, {cut});
    const auto* pl = ON_PolylineCurve::Cast(r.geo(rect));
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 6 && near(pl->m_pline[0], P(5, 0)));
}

TEST(split_5_rectangle)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,6"});
    const auto r = s.doc.objects().back().id;
    const auto v = s.line(5, -2, 5, 8);
    s.split({r}, {v});
    CHECK(s.count<ON_PolylineCurve>() == 2);
    for (const auto& o : s.doc.objects())
        if (const auto* pl = ON_PolylineCurve::Cast(o.geometry.get())) CHECK(!pl->IsClosed() && pl->m_pline.Count() == 4);
}

TEST(split_6_rounded_rectangle)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "1"});
    const auto r = s.doc.objects().back().id;
    const auto v = s.line(5, -2, 5, 8);
    s.split({r}, {v});
    CHECK(s.count<ON_PolyCurve>() == 2);
    for (const auto& o : s.doc.objects())
        if (const auto* pc = ON_PolyCurve::Cast(o.geometry.get())) {
            CHECK(!pc->IsClosed() && pc->IsValid());
            for (int i = 0; i < pc->Count(); ++i)
                if (const auto* a = ON_ArcCurve::Cast(pc->SegmentCurve(i))) CHECK(std::abs(a->m_arc.Radius() - 1) < 1e-12);
        }
}

TEST(split_7_enter_alone_uses_all_other_curves)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0);
    s.line(-5, -5, -5, 5);
    s.line(5, -5, 5, 5);
    s.split({h}, {});
    CHECK(s.doc.objects().size() == 5);
}

TEST(split_8_point_at_the_middle)
{
    Session s;
    const auto h = s.line(0, 0, 10, 0);
    s.doc.setSelection({h});
    s.type({"Split", "Point"});
    CHECK(s.run.prompt().text == "Point on curve to split at");
    s.run.input(dn::Input::picked(P(5, 0.3)));  // off the line: its nearest point is used
    s.type({""});
    CHECK(s.doc.objects().size() == 2);
    const auto* a = ON_LineCurve::Cast(s.geo(h));
    CHECK(a && near(a->m_line.to, P(5, 0)) && std::abs(a->m_line.Length() - 5) < 1e-9);
}

TEST(split_9_point_on_a_circle)
{
    Session s;
    s.type({"Circle", "0,0", "5"});
    const auto c = s.doc.objects().back().id;
    s.doc.setSelection({c});
    s.type({"Split", "Point", "0,5", "0,-5", ""});
    CHECK(s.count<ON_ArcCurve>() == 2);
    for (const auto& o : s.doc.objects())
        CHECK(std::abs(ON_ArcCurve::Cast(o.geometry.get())->m_arc.AngleDegrees() - 180) < 1e-9);
    // Point needs exactly one curve.
    Session t;
    const auto a = t.line(0, 0, 10, 0), b = t.line(0, 5, 10, 5);
    t.doc.setSelection({a, b});
    t.type({"Split", "Point"});
    CHECK(t.run.active() && t.run.prompt().text.rfind("Select cutting objects", 0) == 0);
    t.run.input(dn::Input::escape());
}

TEST(split_10_no_intersection)
{
    Session s;
    const auto h = s.line(0, 0, 10, 0), far = s.line(20, 20, 30, 20);
    s.split({h}, {far});
    CHECK(!s.run.active() && s.doc.objects().size() == 2);
}

TEST(split_11_undo)
{
    Session s;
    const auto h = s.line(-10, 0, 10, 0), v = s.line(0, -10, 0, 10);
    s.split({h, v}, {});
    CHECK(s.doc.objects().size() == 4);
    s.type({"Undo"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(split_12_saved_and_reopened)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "1", "Circle", "20,3", "3"});
    const auto r = s.doc.objects()[0].id, c = s.doc.objects()[1].id;
    const auto h = s.line(-5, 3, 30, 3);
    s.split({r, c}, {h});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_split.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 5);
    for (const auto& o : back.objects()) CHECK(o.geometry->IsValid());
    std::filesystem::remove(path);
}

// Splitting several curves with each other: every curve is cut where any of the others crossed it
// before the command, not by what is left of curves split earlier in the same command.
TEST(split_13_mutual_split_uses_the_curves_as_they_were)
{
    Session s;
    // Four lines like a user's sketch: each crosses at least two others.
    const auto a = s.line(2, 10, 6, 0), b = s.line(1, 3, 9, 6), c = s.line(7, 11, 4, -7), d = s.line(12, 5, 0, -2);
    s.split({a, b, c, d}, {});
    // Count the true crossings of the original lines.
    const ON_Line L[4] = {ON_Line(ON_3dPoint(2, 10, 0), ON_3dPoint(6, 0, 0)), ON_Line(ON_3dPoint(1, 3, 0), ON_3dPoint(9, 6, 0)),
                          ON_Line(ON_3dPoint(7, 11, 0), ON_3dPoint(4, -7, 0)), ON_Line(ON_3dPoint(12, 5, 0), ON_3dPoint(0, -2, 0))};
    int crossings = 0;
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j) {
            double p = 0, q = 0;
            if (ON_Intersect(L[i], L[j], &p, &q) && p > 0 && p < 1 && q > 0 && q < 1) ++crossings;
        }
    // Each crossing cuts both lines once: 4 lines + 2 pieces per crossing.
    CHECK(int(s.doc.objects().size()) == 4 + 2 * crossings);
}
