// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Join, JoinCopy and Explode (docs/commands/join_explode.md, section 8).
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
    void selectAll()
    {
        std::vector<dn::ObjectId> ids;
        for (const auto& o : doc.objects()) ids.push_back(o.id);
        doc.setSelection(ids);
    }
    template <class T> const T* only() const
    {
        return doc.objects().size() == 1 ? T::Cast(doc.objects()[0].geometry.get()) : nullptr;
    }
    int count(const std::function<bool(const ON_Geometry*)>& f) const
    {
        int n = 0;
        for (const auto& o : doc.objects()) n += f(o.geometry.get()) ? 1 : 0;
        return n;
    }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-12) { return a.DistanceTo(b) <= e; }
auto isLine = [](const ON_Geometry* g) { return ON_LineCurve::Cast(g) != nullptr; };
auto isArc = [](const ON_Geometry* g) { return ON_ArcCurve::Cast(g) != nullptr; };
}  // namespace

TEST(join_1_explode_rectangle)
{
    Session s;
    s.type({"Rectangle", "0,0", "10,5"});
    s.selectAll();
    s.type({"Explode"});
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 4 && s.count(isLine) == 4);
    CHECK(s.doc.selected().size() == 4);
    const auto* first = ON_LineCurve::Cast(s.doc.objects()[0].geometry.get());
    CHECK(first && near(first->m_line.from, ON_3dPoint(0, 0, 0)) && near(first->m_line.to, ON_3dPoint(10, 0, 0)));
}

TEST(join_2_explode_rounded_rectangle)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "1"});
    s.selectAll();
    s.type({"Explode"});
    CHECK(s.count(isLine) == 4 && s.count(isArc) == 4);
    for (const auto& o : s.doc.objects())
        if (const auto* a = ON_ArcCurve::Cast(o.geometry.get())) CHECK(std::abs(a->m_arc.Radius() - 1) < 1e-12);
}

TEST(join_3_explode_single_pieces)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.type({"Circle", "0,0", "5"});
    s.selectAll();
    s.type({"Explode"});
    CHECK(s.doc.objects().size() == 2);
}

TEST(join_4_lines_into_a_closed_polyline)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.line(10, 5, 10, 0);  // reversed
    s.line(10, 5, 0, 5);
    s.line(0, 5, 0, 0);
    s.selectAll();
    s.type({"Join"});
    const auto* pl = s.only<ON_PolylineCurve>();
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 5);
    CHECK(pl && near(pl->m_pline[0], pl->m_pline[4]));
    CHECK(s.doc.selected().size() == 1);
}

TEST(join_5_line_arc_line)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.type({"Arc", "StartEnd", "10,0", "10,10", "Direction", "20,0"});
    s.line(10, 10, 0, 10);
    s.selectAll();
    s.type({"Join"});
    const auto* pc = s.only<ON_PolyCurve>();
    CHECK(pc && pc->Count() == 3 && !pc->IsClosed());
    CHECK(pc && ON_ArcCurve::Cast(pc->SegmentCurve(1)) &&
          std::abs(ON_ArcCurve::Cast(pc->SegmentCurve(1))->m_arc.Radius() - 5) < 1e-12);
}

TEST(join_6_polycurve_and_line_without_nesting)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", ""});  // line + arc
    s.line(10, 10, 0, 10);
    s.selectAll();
    s.type({"Join"});
    const auto* pc = s.only<ON_PolyCurve>();
    CHECK(pc && pc->Count() == 3);
    for (int i = 0; pc && i < pc->Count(); ++i) CHECK(!ON_PolyCurve::Cast(pc->SegmentCurve(i)));
}

TEST(join_7_two_separate_chains)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.line(10, 0, 10, 10);
    s.line(50, 0, 60, 0);
    s.line(60, 0, 60, 10);
    s.selectAll();
    s.type({"Join"});
    CHECK(s.doc.objects().size() == 2);
    CHECK(s.count([](const ON_Geometry* g) { return ON_PolylineCurve::Cast(g) != nullptr; }) == 2);
}

TEST(join_8_small_gap_is_closed)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.line(10.0005, 0, 10, 10);
    s.selectAll();
    s.type({"Join"});
    const auto* pl = s.only<ON_PolylineCurve>();
    CHECK(pl && pl->m_pline.Count() == 3 && near(pl->m_pline[1], ON_3dPoint(10, 0, 0)));
}

TEST(join_9_larger_gap_is_not_joined)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.line(10.01, 0, 10, 10);
    s.selectAll();
    s.type({"Join"});
    CHECK(s.doc.objects().size() == 2 && s.count(isLine) == 2);
}

TEST(join_10_explode_then_join_round_trip)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,6", "1"});
    std::vector<ON_3dPoint> joints;
    if (const auto* before = ON_PolyCurve::Cast(s.doc.objects()[0].geometry.get()))
        for (int i = 0; i < before->Count(); ++i) joints.push_back(before->SegmentCurve(i)->PointAtStart());
    s.selectAll();
    s.type({"Explode", "Join"});  // Explode leaves the pieces selected
    const auto* pc = s.only<ON_PolyCurve>();
    CHECK(pc && pc->IsClosed() && pc->Count() == 8 && joints.size() == 8);
    for (int i = 0; pc && i < pc->Count() && i < int(joints.size()); ++i)
        CHECK(near(pc->SegmentCurve(i)->PointAtStart(), joints[size_t(i)], 1e-9));
    Session t;
    t.type({"Rectangle", "0,0", "10,5"});
    t.selectAll();
    t.type({"Explode", "Join"});
    const auto* pl = t.only<ON_PolylineCurve>();
    CHECK(pl && pl->IsClosed() && pl->m_pline.Count() == 5 && near(pl->m_pline[2], ON_3dPoint(10, 5, 0)));
}

TEST(join_11_join_copy_keeps_the_originals)
{
    Session s;
    const dn::ObjectId a = s.line(0, 0, 10, 0), b = s.line(10, 0, 10, 10);
    s.selectAll();
    s.type({"JoinCopy"});
    CHECK(s.doc.objects().size() == 3 && s.doc.find(a) && s.doc.find(b));
    const auto sel = s.doc.selected();
    CHECK(sel.size() == 1 && sel[0] != a && sel[0] != b);
}

TEST(join_12_undo)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.line(10, 0, 10, 10);
    s.selectAll();
    s.type({"Join", "Undo"});
    CHECK(s.doc.objects().size() == 2 && s.count(isLine) == 2);
    s.type({"Rectangle", "20,0", "30,5"});
    s.doc.setSelection({s.doc.objects().back().id});
    s.type({"Explode", "Undo"});
    CHECK(s.doc.objects().size() == 3);
    // A single curve, or nothing selected then Enter: nothing changes.
    Session t;
    t.line(0, 0, 10, 0);
    t.selectAll();
    t.type({"Join"});
    CHECK(!t.run.active() && t.doc.objects().size() == 1);
    t.doc.clearSelection();
    t.type({"Join"});
    CHECK(t.run.active() && t.run.prompt().selectObjects);
    t.type({""});
    CHECK(!t.run.active());
}

TEST(join_13_saved_and_reopened)
{
    Session s;
    s.line(0, 0, 10, 0);
    s.type({"Arc", "StartEnd", "10,0", "10,10", "Direction", "20,0"});
    s.line(10, 10, 0, 10);
    s.line(0, 10, 0, 0);
    s.selectAll();
    s.type({"Join"});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_join.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    const auto* pc = back.objects().size() == 1 ? ON_PolyCurve::Cast(back.objects()[0].geometry.get()) : nullptr;
    CHECK(pc && pc->IsValid() && pc->IsClosed() && pc->Count() == 4);
    std::filesystem::remove(path);
}
