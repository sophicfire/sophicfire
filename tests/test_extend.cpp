// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Extend (docs/commands/extend.md, section 8).
#include <cmath>
#include <filesystem>

#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
// Extend remembers its Type from the last finished run, in this program: each test starts from Natural (the
// default), whichever test ran before it (tests run in file-name order).
void startNatural()
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    doc.add(ON_LineCurve(ON_3dPoint(0, 0, 0), ON_3dPoint(1, 0, 0)));
    run.typed("Extend");
    run.typed("");  // every curve a boundary
    if (!run.prompt().options.empty() && run.prompt().options[0].value != "Natural") run.typed("Natural");
    run.typed("");  // finished: remembered
}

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
    void pick(dn::ObjectId id, double x, double y) { run.input(dn::Input::pickedCurve(id, ON_3dPoint(x, y, 0))); }
    void extendWith(std::vector<dn::ObjectId> boundaries)
    {
        doc.setSelection(boundaries);
        type({"Extend"});
        if (boundaries.empty()) type({""});
    }
    ON_Line lineOf(dn::ObjectId id) const
    {
        const auto* l = doc.find(id) ? ON_LineCurve::Cast(doc.find(id)->geometry.get()) : nullptr;
        return l ? l->m_line : ON_Line(ON_3dPoint::UnsetPoint, ON_3dPoint::UnsetPoint);
    }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
};
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-9) { return a.DistanceTo(b) <= e; }
bool isLine(const ON_Line& l, ON_3dPoint a, ON_3dPoint b) { return near(l.from, a) && near(l.to, b); }
ON_3dPoint P(double x, double y) { return ON_3dPoint(x, y, 0); }
}  // namespace

TEST(extend_1_line_to_a_boundary)
{
    startNatural();
    Session s;
    const auto l = s.line(0, 0, 5, 0), b = s.line(10, -5, 10, 5);
    s.extendWith({b});
    s.pick(l, 4, 0);
    CHECK(s.run.active());
    s.type({""});
    CHECK(!s.run.active() && isLine(s.lineOf(l), P(0, 0), P(10, 0)));
    CHECK(s.doc.selected().empty());
}

TEST(extend_2_the_end_nearer_the_click)
{
    startNatural();
    Session s;
    const auto l = s.line(0, 0, 5, 0), b = s.line(-3, -5, -3, 5);
    s.line(10, -5, 10, 5);
    s.extendWith({});
    s.pick(l, 1, 0);
    s.type({""});
    CHECK(isLine(s.lineOf(l), P(-3, 0), P(5, 0)));
    (void)b;
}

TEST(extend_3_stops_at_the_first_boundary)
{
    startNatural();
    Session s;
    const auto l = s.line(0, 0, 5, 0), far = s.line(15, -5, 15, 5), first = s.line(10, -5, 10, 5);
    s.extendWith({far, first});
    s.pick(l, 4, 0);
    s.type({""});
    CHECK(isLine(s.lineOf(l), P(0, 0), P(10, 0)));
}

TEST(extend_4_arc_round_its_circle)
{
    startNatural();
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});  // from (5,0) to (0,5)
    const auto a = s.doc.objects().back().id;
    const auto b = s.line(-10, -3, 10, -3);
    s.extendWith({b});
    s.pick(a, 5, 0.5);  // the (5,0) end: extends clockwise, down to y = -3
    s.type({""});
    const auto* arc = ON_ArcCurve::Cast(s.geo(a));
    CHECK(arc && std::abs(arc->m_arc.Radius() - 5) < 1e-12 && near(arc->m_arc.Center(), P(0, 0)));
    const bool reached = arc && (near(arc->PointAtStart(), P(4, -3)) || near(arc->PointAtEnd(), P(4, -3)));
    CHECK(reached);
    CHECK(arc && (near(arc->PointAtStart(), P(0, 5)) || near(arc->PointAtEnd(), P(0, 5))));
}

TEST(extend_5_line_to_a_circle_takes_the_nearer_crossing)
{
    startNatural();
    Session s;
    s.type({"Circle", "20,0", "5"});
    const auto c = s.doc.objects().back().id;
    const auto l = s.line(0, 0, 5, 0);
    s.extendWith({c});
    s.pick(l, 4, 0);
    s.type({""});
    CHECK(isLine(s.lineOf(l), P(0, 0), P(15, 0)));
}

TEST(extend_6_polyline_last_segment)
{
    startNatural();
    Session s;
    s.type({"Polyline", "0,10", "0,0", "5,0", ""});
    const auto pl = s.doc.objects().back().id;
    const auto b = s.line(10, -5, 10, 5);
    s.extendWith({b});
    s.pick(pl, 4.5, 0);
    s.type({""});
    const auto* p = ON_PolylineCurve::Cast(s.geo(pl));
    CHECK(p && p->m_pline.Count() == 3 && near(p->m_pline[0], P(0, 10)) && near(p->m_pline[1], P(0, 0)) &&
          near(p->m_pline[2], P(10, 0)));
}

TEST(extend_7_polycurve_ending_in_an_arc)
{
    startNatural();
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "10,10", ""});  // line, then a half circle round (10,5) up to (10,10)
    const auto pc = s.doc.objects().back().id;
    const auto b = s.line(0, 5, 20, 5);  // crosses the circle again at (5,5) going on round
    s.extendWith({b});
    s.pick(pc, 10, 10);
    s.type({""});
    const auto* c = ON_PolyCurve::Cast(s.geo(pc));
    CHECK(c && c->Count() == 2 && near(c->PointAtEnd(), P(5, 5)));
    const auto* arc = c ? ON_ArcCurve::Cast(c->SegmentCurve(1)) : nullptr;
    CHECK(arc && std::abs(arc->m_arc.Radius() - 5) < 1e-9 && std::abs(arc->m_arc.AngleDegrees() - 270) < 1e-9);
}

TEST(extend_8_refused)
{
    startNatural();
    Session s;
    const auto l = s.line(0, 0, 5, 0), b = s.line(10, 5, 10, 15);  // the boundary is not ahead
    s.extendWith({b});
    s.pick(l, 4, 0);
    CHECK(s.run.active() && isLine(s.lineOf(l), P(0, 0), P(5, 0)));
    s.type({""});
    Session t;
    t.type({"Circle", "0,0", "5"});
    const auto c = t.doc.objects().back().id;
    t.line(-10, 0, 10, 0);
    t.extendWith({});
    t.pick(c, 5, 0);
    CHECK(t.run.active() && ON_ArcCurve::Cast(t.geo(c))->IsCircle());
    t.type({""});
}

TEST(extend_9_enter_alone_uses_all_curves)
{
    startNatural();
    Session s;
    const auto l = s.line(0, 0, 5, 0);
    s.line(8, -5, 8, 5);
    s.extendWith({});
    CHECK(s.run.prompt().pickCurve);
    s.pick(l, 4, 0);
    s.type({""});
    CHECK(isLine(s.lineOf(l), P(0, 0), P(8, 0)));
}

TEST(extend_10_undo_inside_the_command)
{
    startNatural();
    Session s;
    const auto a = s.line(0, 0, 5, 0), c = s.line(0, 2, 5, 2);
    s.line(10, -5, 10, 5);
    s.extendWith({});
    s.pick(a, 4, 0);
    s.pick(c, 4, 2);
    s.type({"Undo"});
    CHECK(isLine(s.lineOf(a), P(0, 0), P(10, 0)) && isLine(s.lineOf(c), P(0, 2), P(5, 2)));
    s.type({""});
}

TEST(extend_11_one_undo_for_the_command)
{
    startNatural();
    Session s;
    const auto a = s.line(0, 0, 5, 0), c = s.line(0, 2, 5, 2);
    s.line(10, -5, 10, 5);
    s.extendWith({});
    s.pick(a, 4, 0);
    s.pick(c, 4, 2);
    s.type({"", "Undo"});
    CHECK(isLine(s.lineOf(a), P(0, 0), P(5, 0)) && isLine(s.lineOf(c), P(0, 2), P(5, 2)));
}

TEST(extend_12_saved_and_reopened)
{
    startNatural();
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});
    const auto a = s.doc.objects().back().id;
    const auto l = s.line(10, 10, 15, 10);
    s.line(-10, -3, 20, -3);
    s.line(20, 0, 20, 20);
    s.extendWith({});
    s.pick(a, 5, 0.5);
    s.pick(l, 14, 10);
    s.type({""});
    const std::string path = (std::filesystem::temp_directory_path() / "dnurbs_test_extend.3dm").string();
    CHECK(dn::write3dm(s.doc, path));
    dn::Document back;
    CHECK(dn::read3dm(back, path));
    CHECK(back.objects().size() == 4);
    for (const auto& o : back.objects()) CHECK(o.geometry->IsValid());
    std::filesystem::remove(path);
}

TEST(extend_13_menu_item_runs_extend)
{
    startNatural();
    Session s;
    s.line(0, 0, 5, 0);
    CHECK(s.run.start("Extend", ""));
    CHECK(s.run.runningName() == "Extend");
    s.run.input(dn::Input::escape());
}

// Type=Line: an arc whose circle never reaches the boundary is carried on along its tangent.
TEST(extend_14_type_line_for_an_arc)
{
    startNatural();
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});  // quarter circle from (5,0) to (0,5); its circle stays within radius 5
    const auto a = s.doc.objects().back().id;
    const auto b = s.line(-8, -20, -8, 20);  // x = -8: the circle never gets there
    s.extendWith({b});
    CHECK(s.run.prompt().options[0].name == "Type" && s.run.prompt().options[0].value == "Natural");
    s.pick(a, 0.5, 5);  // the (0,5) end
    CHECK(s.run.active() && ON_ArcCurve::Cast(s.geo(a)));  // Natural: refused
    s.type({"Type"});
    CHECK(s.run.prompt().options[0].value == "Line");
    s.pick(a, 0.5, 5);  // on along the tangent at (0,5), which points to -x
    s.type({""});
    const auto* pc = ON_PolyCurve::Cast(s.geo(a));
    CHECK(pc && pc->Count() == 2 && ON_ArcCurve::Cast(pc->SegmentCurve(0)) && ON_LineCurve::Cast(pc->SegmentCurve(1)));
    CHECK(pc && near(pc->PointAtEnd(), P(-8, 5)));
    const ON_Curve* arcSeg = pc ? pc->SegmentCurve(0) : nullptr;
    const ON_Curve* lineSeg = pc ? pc->SegmentCurve(1) : nullptr;
    const ON_3dVector t1 = arcSeg ? arcSeg->TangentAt(arcSeg->Domain()[1]) : ON_3dVector::ZeroVector;
    const ON_3dVector t2 = lineSeg ? lineSeg->TangentAt(lineSeg->Domain()[0]) : ON_3dVector::ZeroVector;
    CHECK((t1 - t2).Length() < 1e-9);  // tangent at the joint

    // The tangent can miss too: from (0,5) along -x, a boundary at y = 10 is never met.
    Session t;
    t.type({"Arc", "0,0", "5,0", "90"});
    const auto a2 = t.doc.objects().back().id;
    t.extendWith({t.line(-20, 10, 20, 10)});
    CHECK(t.run.prompt().options[0].value == "Line");  // remembered from the Extend above
    t.pick(a2, 0.5, 5);
    CHECK(t.run.active() && ON_ArcCurve::Cast(t.geo(a2)));
    t.type({"Natural", ""});  // leave Type=Natural for later runs
    t.type({"Extend", ""});
    CHECK(t.run.prompt().options[0].value == "Natural");
    t.type({""});
}

TEST(extend_toolbar_variants)
{
    startNatural();
    // The Extend flyout: "Line" starts Extend with Type=Line, "to boundary" as it was last used
    // (docs/commands/extend.md).
    Session s;
    s.type({"Arc", "0,0", "5,0", "90"});  // quarter circle from (5,0) to (0,5)
    const auto a = s.doc.objects().back().id;
    const auto b = s.line(-8, -20, -8, 20);
    s.doc.setSelection({b});
    s.run.start("Extend", "Line");
    CHECK(s.run.prompt().options[0].value == "Line");
    s.pick(a, 0.5, 5);
    s.type({"Natural", ""});  // back to Natural for later runs
    const auto* pc = ON_PolyCurve::Cast(s.geo(a));
    CHECK(pc && near(pc->PointAtEnd(), P(-8, 5)));
    // "to boundary": a line on to a boundary, as plain Extend.
    Session t;
    const auto l = t.line(0, 0, 5, 0), wall = t.line(10, -5, 10, 5);
    t.doc.setSelection({wall});
    t.run.start("Extend", "to boundary");
    CHECK(t.run.prompt().options[0].value == "Natural");
    t.pick(l, 4.5, 0);
    t.type({""});
    CHECK(isLine(t.lineOf(l), P(0, 0), P(10, 0)));
}
