// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The partly done drawing commands finished (docs/commands/draw_partials_finish.md, sections 5 and 6): one test per
// item of the list, and the acceptance rows.
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/DrawPartials.h"
#include "core/commands/DrawPartialsCommands.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double e = 1e-6) { return a.DistanceTo(b) <= e; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId line(double x0, double y0, double x1, double y1)
    {
        return doc.add(ON_LineCurve(P(x0, y0), P(x1, y1)));
    }
    void pick(dn::ObjectId id, double x, double y) { run.input(dn::Input::pickedCurve(id, P(x, y))); }
    void esc() { run.input(dn::Input::escape()); }
    const ON_Geometry* geo(dn::ObjectId id) const { return doc.find(id) ? doc.find(id)->geometry.get() : nullptr; }
    const ON_Curve* last() const
    {
        return doc.objects().empty() ? nullptr : ON_Curve::Cast(doc.objects().back().geometry.get());
    }
};

// The distance from p to the curve.
double off(const ON_Curve& c, const ON_3dPoint& p) { return c.PointAt(dn::closestParameter(c, p)).DistanceTo(p); }

ON_3dVector tangentAt(const ON_Curve& c, bool end)
{
    ON_3dVector t = c.TangentAt(end ? c.Domain().Max() : c.Domain().Min());
    t.Unitize();
    return t;
}
}  // namespace

// ---------------------------------------------------------------- Polyline: ByLine, ByArc, ByArcToPoint, ByArcWithCenter

// Acceptance 2: two straight segments, then ByArc: the third segment is an arc tangent to the second.
TEST(draw_partials_polyline_byarc_tangent)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "10,10", "ByArc", "0,10", ""});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    CHECK(pc && pc->Count() == 3);
    const auto* arc = pc ? ON_ArcCurve::Cast(pc->SegmentCurve(2)) : nullptr;
    CHECK(arc != nullptr);
    if (arc) {
        CHECK((tangentAt(*arc, false) - ON_3dVector(0, 1, 0)).Length() < 1e-9);  // leaves (10,10) going +y, as the line did
        CHECK(near(arc->PointAtEnd(), P(0, 10)));
        CHECK(near(arc->m_arc.Center(), P(5, 10)));
    }
}

TEST(draw_partials_polyline_byarc_to_point)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "ByArcToPoint", "15,5", "10,10", ""});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    const auto* arc = pc && pc->Count() == 2 ? ON_ArcCurve::Cast(pc->SegmentCurve(1)) : nullptr;
    CHECK(arc && near(arc->m_arc.Center(), P(10, 5)) && std::abs(arc->m_arc.Radius() - 5) < 1e-9);
    CHECK(arc && off(*arc, P(15, 5)) < 1e-9 && near(arc->PointAtEnd(), P(10, 10)));
}

TEST(draw_partials_polyline_byarc_with_center)
{
    Session s;
    // Round (10,5) from (10,0) to the ray through (10,10): it leaves going +x, the way the chain went.
    s.type({"Polyline", "0,0", "10,0", "ByArcWithCenter", "10,5", "10,10", ""});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    const auto* arc = pc && pc->Count() == 2 ? ON_ArcCurve::Cast(pc->SegmentCurve(1)) : nullptr;
    CHECK(arc && near(arc->m_arc.Center(), P(10, 5)) && near(arc->PointAtEnd(), P(10, 10)));
    CHECK(arc && (tangentAt(*arc, false) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
    // An angle typed instead of the end: 90 degrees anticlockwise.
    Session t;
    t.type({"Polyline", "0,0", "10,0", "ByArcWithCenter", "10,5", "90", ""});
    const auto* pc2 = ON_PolyCurve::Cast(t.last());
    CHECK(pc2 && pc2->Count() == 2 && near(pc2->PointAtEnd(), P(15, 5)));
}

TEST(draw_partials_polyline_byline_back)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "ByArc", "10,10", "ByLine", "0,10", ""});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    CHECK(pc && pc->Count() == 3 && ON_ArcCurve::Cast(pc->SegmentCurve(1)) && ON_LineCurve::Cast(pc->SegmentCurve(2)));
}

// The buttons (or the names typed) while Polyline runs keep it running; on their own they say where they work.
TEST(draw_partials_by_commands_inside_and_alone)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0"});
    s.run.start("ByArc");
    CHECK(s.run.active() && s.run.runningName() == "Polyline");
    CHECK(s.run.prompt().options.size() && s.run.prompt().options[0].value == "Arc");
    s.run.start("ByLine");
    CHECK(s.run.active() && s.run.prompt().options[0].value == "Line");
    s.type({""});
    Session t;
    for (const char* n : {"ByLine", "ByArc", "ByArcToPoint", "ByArcWithCenter"}) {
        t.said.clear();
        t.run.typed(n);
        CHECK(!t.run.active() && t.said.find("while Polyline runs") != std::string::npos && t.doc.objects().empty());
    }
}

// Polyline: a radius typed in Arc mode fixes the next tangent arc's radius.
TEST(draw_partials_polyline_arc_radius)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Mode", "5", "20,5", ""});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    const auto* arc = pc && pc->Count() == 2 ? ON_ArcCurve::Cast(pc->SegmentCurve(1)) : nullptr;
    CHECK(arc && std::abs(arc->m_arc.Radius() - 5) < 1e-9 && near(arc->m_arc.Center(), P(10, 5)) && near(arc->PointAtEnd(), P(15, 5)));
}

// Polyline: Helpers draws (and snaps to) lines along and square to the last segment at its end.
TEST(draw_partials_polyline_helpers)
{
    Session s;
    s.type({"Polyline", "0,0", "10,0", "Helpers"});
    CHECK(s.run.prompt().options.size() > 1 && s.run.prompt().options[1].name == "Helpers" && s.run.prompt().options[1].value == "Yes");
    const dn::Preview pv = s.run.preview(P(12, 3));
    bool along = false, square = false;
    for (const auto& g : pv.guides)
        if (g.size() == 2) {
            const ON_Line l(g[0], g[1]);
            ON_3dVector d = l.Direction();
            d.Unitize();
            if (std::abs(std::abs(d.x) - 1) < 1e-9 && l.DistanceTo(P(10, 0)) < 1e-9) along = true;
            if (std::abs(std::abs(d.y) - 1) < 1e-9 && l.DistanceTo(P(10, 0)) < 1e-9) square = true;
        }
    CHECK(along && square);
    CHECK(s.run.snapTargets().size() == 3);  // the chain and the two helpers
    s.type({"Helpers"});  // off again for later runs
    s.esc();
}

// Polyline and Curve: PersistentClose makes Enter close the curve.
TEST(draw_partials_persistent_close)
{
    Session s;
    s.type({"Polyline", "0,0", "PersistentClose", "10,0", "10,10", ""});
    const auto* pl = ON_PolylineCurve::Cast(s.last());
    CHECK(pl && pl->IsClosed() && pl->PointCount() == 4);
    s.type({"Polyline", "0,0", "PersistentClose"});  // off again
    s.esc();
    Session t;
    t.type({"Curve", "0,0", "PersistentClose", "10,0", "10,10", "0,10", ""});
    const auto* n = ON_NurbsCurve::Cast(t.last());
    CHECK(n && n->IsClosed() && n->IsPeriodic());
    t.type({"Curve", "0,0", "PersistentClose"});
    t.esc();
}

// Curve: Sharp closes with a corner at the start.
TEST(draw_partials_curve_sharp_close)
{
    Session s;
    s.type({"Curve", "0,0", "Sharp", "10,0", "10,10", "0,10", "Close"});
    const auto* n = ON_NurbsCurve::Cast(s.last());
    CHECK(n && n->IsClosed() && !n->IsPeriodic());
    if (n) CHECK((tangentAt(*n, false) - tangentAt(*n, true)).Length() > 0.1);  // a corner where it closes
    s.type({"Curve", "0,0", "Sharp"});  // off again
    s.esc();
    // InterpCrv too: through every point, a corner at the start.
    s.type({"InterpCrv", "0,0", "Sharp", "10,0", "10,10", "0,10", "Close"});
    const auto* m = ON_NurbsCurve::Cast(s.last());
    CHECK(m && m->IsClosed() && off(*m, P(10, 10)) < 1e-9);
    s.type({"InterpCrv", "0,0", "Sharp"});
    s.esc();
}

// ---------------------------------------------------------------- Arc

TEST(draw_partials_arc_start_direction_end)
{
    Session s;
    s.run.start("Arc", "Start, Direction at start, end");
    s.type({"0,0", "0,10", "10,0"});
    const auto* a = ON_ArcCurve::Cast(s.last());
    CHECK(a && near(a->m_arc.Center(), P(5, 0)) && std::abs(a->m_arc.AngleDegrees() - 180) < 1e-9);
    CHECK(a && (tangentAt(*a, false) - ON_3dVector(0, 1, 0)).Length() < 1e-9);
}

TEST(draw_partials_arc_tangent_tangent_radius)
{
    Session s;
    const auto x = s.line(0, 0, 20, 0), y = s.line(0, 0, 0, 20);
    s.run.start("Arc", "Tangent, Tangent, Radius");
    s.pick(x, 10, 0);
    s.pick(y, 0, 10);
    s.type({"3"});
    const auto* a = ON_ArcCurve::Cast(s.last());
    CHECK(a && near(a->m_arc.Center(), P(3, 3)) && std::abs(a->m_arc.Radius() - 3) < 1e-6);
    CHECK(a && near(a->PointAtStart(), P(3, 0)) && near(a->PointAtEnd(), P(0, 3)) && a->m_arc.AngleDegrees() < 180);
}

TEST(draw_partials_arc_tangent_to_curves)
{
    Session s;
    const auto x = s.line(0, 0, 20, 0), y = s.line(0, 0, 0, 20);
    s.run.start("Arc", "Tangent to Curves");
    s.pick(x, 10, 0);
    s.pick(y, 0, 10);
    s.type({"1,1"});  // a point the arc passes: of the two circles, the one touching nearer the picks
    const auto* a = ON_ArcCurve::Cast(s.last());
    const double r = 2 + std::sqrt(2.0);
    CHECK(a && std::abs(a->m_arc.Radius() - r) < 1e-6 && near(a->m_arc.Center(), P(r, r)));
    CHECK(a && off(*a, P(1, 1)) < 1e-6);
}

TEST(draw_partials_arc_extension)
{
    Session s;
    const auto l = s.line(0, 0, 10, 0);
    s.type({"Arc", "Extension"});
    s.pick(l, 9, 0);
    s.type({"10,10"});
    const auto* a = ON_ArcCurve::Cast(s.last());
    CHECK(a && near(a->PointAtStart(), P(10, 0)) && near(a->m_arc.Center(), P(10, 5)) && near(a->PointAtEnd(), P(10, 10)));
    CHECK(a && (tangentAt(*a, false) - ON_3dVector(1, 0, 0)).Length() < 1e-9);
}

// ---------------------------------------------------------------- Circle

TEST(draw_partials_circle_tangent_tangent_radius)
{
    Session s;
    const auto x = s.line(0, 0, 20, 0), y = s.line(0, 0, 0, 20);
    s.run.start("Circle", "Tangent, Tangent, Radius");
    s.pick(x, 5, 0);
    s.pick(y, 0, 5);
    s.type({"2"});
    const auto* c = ON_ArcCurve::Cast(s.last());
    CHECK(c && c->IsClosed() && near(c->m_arc.Center(), P(2, 2)) && std::abs(c->m_arc.Radius() - 2) < 1e-6);
}

TEST(draw_partials_circle_tangent_three_curves)
{
    Session s;
    const auto x = s.line(-10, 0, 20, 0), y = s.line(0, -10, 0, 20), h = s.line(-5, 15, 15, -5);  // x + y = 10
    s.type({"Circle", "Tangent"});
    s.pick(x, 3, 0);
    s.pick(y, 0, 3);
    s.pick(h, 5, 5);
    const double r = (20 - std::sqrt(200.0)) / 2;  // the right triangle's incircle
    const auto* c = ON_ArcCurve::Cast(s.last());
    CHECK(c && c->IsClosed() && std::abs(c->m_arc.Radius() - r) < 1e-6 && near(c->m_arc.Center(), P(r, r)));
    // Two curves and a point.
    Session t;
    const auto x2 = t.line(0, 0, 20, 0), y2 = t.line(0, 0, 0, 20);
    t.run.start("Circle", "Tangent");
    t.pick(x2, 3, 0);
    t.pick(y2, 0, 3);
    t.type({"5,5"});
    const auto* c2 = ON_ArcCurve::Cast(t.last());
    const double r2 = 5 * (2 - std::sqrt(2.0));
    CHECK(c2 && std::abs(c2->m_arc.Radius() - r2) < 1e-6 && off(*c2, P(5, 5)) < 1e-6);
}

TEST(draw_partials_circle_around_curve)
{
    Session s;
    const auto l = s.line(0, 0, 10, 0);
    s.run.start("Circle", "Around Curve");
    s.pick(l, 5, 0);
    s.type({"2"});
    const auto* c = ON_ArcCurve::Cast(s.last());
    CHECK(c && near(c->m_arc.Center(), P(5, 0)) && std::abs(c->m_arc.Radius() - 2) < 1e-9);
    CHECK(c && std::abs(std::abs(c->m_arc.Normal() * ON_3dVector(1, 0, 0)) - 1) < 1e-9);  // square to the line
}

TEST(draw_partials_circle_fit_points)
{
    Session s;
    std::vector<dn::ObjectId> ids;
    for (int i = 0; i < 7; ++i) {
        const double a = 0.9 * i, r = 3 + (i % 2 ? 0.01 : -0.01);
        ids.push_back(s.doc.add(ON_Point(P(1 + r * std::cos(a), 2 + r * std::sin(a), 4))));
    }
    s.doc.setSelection(ids);
    s.run.start("Circle", "Fit Points");
    const auto* c = ON_ArcCurve::Cast(s.last());
    CHECK(c && c->IsClosed() && near(c->m_arc.Center(), P(1, 2, 4), 0.02) && std::abs(c->m_arc.Radius() - 3) < 0.02);
    CHECK(s.said.find("7 points") != std::string::npos);
}

TEST(draw_partials_circle_deformable)
{
    Session s;
    s.type({"Circle", "Deformable", "0,0", "5"});
    const auto* n = ON_NurbsCurve::Cast(s.last());
    CHECK(n && n->IsPeriodic() && n->Degree() == 3 && n->CVCount() == 8 + 3);
    if (n) {
        double worst = 0;
        for (int i = 0; i <= 200; ++i) worst = std::max(worst, std::abs(n->PointAt(n->Domain().ParameterAt(i / 200.0)).DistanceTo(P(0, 0)) - 5));
        CHECK(worst < 0.1);
        CHECK(std::abs(n->PointAt(n->Domain().Min()).DistanceTo(P(0, 0)) - 5) < 1e-9);
    }
    // The degree and point count as options.
    Session t;
    t.type({"Circle", "Deformable", "PointCount", "12", "0,0", "5"});
    const auto* m = ON_NurbsCurve::Cast(t.last());
    CHECK(m && m->CVCount() == 12 + 3);
}

// ---------------------------------------------------------------- Line, Extension

TEST(draw_partials_line_extension)
{
    Session s;
    const auto a = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 5), ON_PI / 2)));  // (5,0) to (0,5)
    s.type({"Line", "Extension"});
    s.pick(a, 0.5, 5);
    s.type({"4"});
    const auto* l = ON_LineCurve::Cast(s.last());
    CHECK(l && near(l->m_line.from, P(0, 5)) && near(l->m_line.to, P(-4, 5)));
}

// ---------------------------------------------------------------- Rectangle, conic corners

TEST(draw_partials_rectangle_conic_corners)
{
    Session s;
    s.type({"Rectangle", "Rounded", "0,0", "10,10", "Corner", "Rho", "0.5", "2"});
    const auto* pc = ON_PolyCurve::Cast(s.last());
    CHECK(pc && pc->IsClosed());
    int conics = 0;
    for (int i = 0; pc && i < pc->Count(); ++i)
        if (const auto* n = ON_NurbsCurve::Cast(pc->SegmentCurve(i)); n && n->IsRational()) {
            ++conics;
            // rho 0.5: middle weight 1, the halfway point a quarter of the way to the corner from the chord's middle.
            ON_3dPoint a, c, b;
            n->GetCV(0, a), n->GetCV(1, c), n->GetCV(2, b);
            CHECK(near(n->PointAt(n->Domain().Mid()), (a + 2 * c + b) / 4, 1e-9));
        }
    CHECK(conics == 4);
    // The quarter circle's rho gives the round corner.
    const auto c = dn::conicCorner(P(8, 0), P(10, 0), P(10, 2), std::sqrt(2.0) - 1);
    CHECK(c && std::abs(c->PointAt(c->Domain().Mid()).DistanceTo(P(8, 2)) - 2) < 1e-9);
}

// ---------------------------------------------------------------- Extend: Type=Arc / Smooth, the arc buttons

TEST(draw_partials_extend_type_arc_and_smooth)
{
    for (const char* type : {"Arc", "Smooth"}) {
        Session s;
        ON_NurbsCurve n;
        ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 5), ON_PI / 2)).GetNurbForm(n);  // a quarter circle as a NURBS curve
        const auto c = s.doc.add(n);
        const auto wall = s.line(-3, -10, -3, 10);
        s.doc.setSelection({wall});
        s.type({"Extend", type});
        s.pick(c, 0.5, 5);  // the (0,5) end
        s.type({"Natural", ""});
        const auto* e = ON_Curve::Cast(s.geo(c));
        if (e && !near(e->PointAtEnd(), P(-3, 4), 1e-6))
            std::printf("  %s: end %g %g, said %s\n", type, e->PointAtEnd().x, e->PointAtEnd().y, s.said.c_str());
        CHECK(e && near(e->PointAtEnd(), P(-3, 4), 1e-6));  // on along the same circle
        if (e) CHECK(off(*e, P(0, 5)) < 1e-9 && std::abs(e->PointAt(e->Domain().ParameterAt(0.9)).DistanceTo(P(0, 0)) - 5) < 1e-6);
    }
    // A straight end with Type=Arc goes straight.
    Session t;
    const auto l = t.line(0, 0, 5, 0), wall = t.line(10, -5, 10, 5);
    t.doc.setSelection({wall});
    t.type({"Extend", "Arc"});
    t.pick(l, 4, 0);
    t.type({"Natural", ""});
    const auto* ll = ON_LineCurve::Cast(t.geo(l));
    CHECK(ll && near(ll->m_line.to, P(10, 0)));
}

TEST(draw_partials_extend_arc_buttons)
{
    Session s;
    const auto l = s.line(0, 0, 10, 0);
    s.run.start("Extend", "Arc, ToPoint");
    s.pick(l, 9, 0);
    s.type({"10,10"});
    const auto* c = ON_Curve::Cast(s.geo(l));
    CHECK(!s.run.active() && c && near(c->PointAtEnd(), P(10, 10)) && near(c->PointAtStart(), P(0, 0)));
    // Keep radius: an arc carried on round its own circle.
    Session t;
    const auto a = t.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(0, 0), 5), ON_PI / 2)));
    t.run.start("Extend", "Arc, Keep radius");
    t.pick(a, 0.5, 5);
    t.type({"-10,0"});
    const auto* ca = ON_Curve::Cast(t.geo(a));
    CHECK(ca && near(ca->PointAtEnd(), P(-5, 0)) && std::abs(ca->PointAt(ca->Domain().Mid()).DistanceTo(P(0, 0)) - 5) < 1e-9);
    // Center: round a centre square to the end's tangent.
    Session u;
    const auto l2 = u.line(0, 0, 10, 0);
    u.run.start("Extend", "Arc, Center");
    u.pick(l2, 9, 0);
    u.type({"12,3", "20,3"});  // the centre moves to (10,3)
    const auto* c2 = ON_Curve::Cast(u.geo(l2));
    CHECK(c2 && near(c2->PointAtEnd(), P(13, 3)));
    // One undo puts it back.
    u.type({"Undo"});
    CHECK(ON_LineCurve::Cast(u.geo(l2)) != nullptr);
}

// ---------------------------------------------------------------- Fillet: closed curves, the preview

TEST(draw_partials_fillet_closed_curve)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 5)));
    const auto l = s.line(3, 0, 20, 0);  // crosses the circle at (5,0)
    s.type({"Fillet", "1"});
    s.pick(circle, 5 * std::cos(0.5), 5 * std::sin(0.5));  // the circle above the line
    s.pick(l, 15, 0);
    CHECK(!s.run.active());
    const auto* c = ON_Curve::Cast(s.geo(circle));
    CHECK(c && !c->IsClosed());
    // Its ends: the fillet's end, and the corner (5,0); it still goes round the far side.
    const auto* ln = ON_Curve::Cast(s.geo(l));
    CHECK(c && (near(c->PointAtStart(), P(5, 0)) || near(c->PointAtEnd(), P(5, 0))));
    CHECK(c && off(*c, P(-5, 0)) < 1e-6 && off(*c, P(0, -5)) < 1e-6);
    // A fillet arc of radius 1 joins the line's new start to the circle's other end.
    const ON_ArcCurve* arc = nullptr;
    for (const auto& o : s.doc.objects())
        if (const auto* a = ON_ArcCurve::Cast(o.geometry.get()); a && !a->IsClosed() && std::abs(a->m_arc.Radius() - 1) < 1e-6) arc = a;
    CHECK(arc && ln);
    if (arc && ln && c) {
        const ON_3dPoint e[2] = {arc->PointAtStart(), arc->PointAtEnd()};
        CHECK((near(e[0], ln->PointAtStart(), 1e-6) || near(e[1], ln->PointAtStart(), 1e-6)));
        const ON_3dPoint free = near(c->PointAtStart(), P(5, 0)) ? c->PointAtEnd() : c->PointAtStart();
        CHECK(near(e[0], free, 1e-6) || near(e[1], free, 1e-6));
    }
}

TEST(draw_partials_fillet_preview)
{
    Session s;
    const auto a = s.line(0, 0, 10, 0), b = s.line(0, 0, 0, 10);
    s.type({"Fillet", "1"});
    s.pick(a, 5, 0);
    CHECK(s.run.prompt().curveUnderCursor);
    s.run.setCurveUnderCursor(std::make_pair(std::uint64_t(b), -1));
    const dn::Preview pv = s.run.preview(P(0, 5));
    bool arc = false;
    for (const auto& c : pv.curves)
        if (const auto* ac = ON_ArcCurve::Cast(c.get()); ac && std::abs(ac->m_arc.Radius() - 1) < 1e-6 && near(ac->m_arc.Center(), P(1, 1))) arc = true;
    CHECK(arc && pv.highlight);
    // The click comes as the curve's "edge" -1.
    s.run.input(dn::Input::pickedEdge(b, -1, P(0, 5)));
    CHECK(!s.run.active());
    const auto* la = ON_LineCurve::Cast(s.geo(a));
    CHECK(la && near(la->m_line.from, P(1, 0)));
}

// ---------------------------------------------------------------- Intersect: points as objects, meshes

TEST(draw_partials_intersect_points_and_meshes)
{
    Session s;
    const auto a = s.line(0, 0, 10, 10), b = s.line(0, 10, 10, 0);
    s.doc.setSelection({a, b});
    s.type({"Intersect"});
    CHECK(s.doc.objects().size() == 3 && ON_Point::Cast(s.doc.objects().back().geometry.get()));
    if (const auto* p = ON_Point::Cast(s.doc.objects().back().geometry.get())) CHECK(near(p->point, P(5, 5)));
    // Two crossing meshes: a curve where they cross.
    Session t;
    ON_Mesh flat, upright;
    for (const auto& q : {P(-5, -5), P(5, -5), P(5, 5), P(-5, 5)}) flat.SetVertex(flat.VertexCount(), q);
    flat.SetQuad(0, 0, 1, 2, 3);
    for (const auto& q : {P(-5, 0, -5), P(5, 0, -5), P(5, 0, 5), P(-5, 0, 5)}) upright.SetVertex(upright.VertexCount(), q);
    upright.SetQuad(0, 0, 1, 2, 3);
    flat.ComputeVertexNormals(), upright.ComputeVertexNormals();
    const auto m1 = t.doc.add(flat), m2 = t.doc.add(upright);
    t.doc.setSelection({m1, m2});
    t.type({"Intersect"});
    const auto* c = t.last();
    CHECK(t.doc.objects().size() == 3 && c && off(*c, P(0, 0)) < 1e-6 && std::abs(c->PointAtStart().y) < 1e-9);
}

// ---------------------------------------------------------------- the new commands

// Acceptance 3: ContinueInterpCrv with two points: longer, the old points still on it.
TEST(draw_partials_continue_interp_crv)
{
    Session s;
    s.type({"InterpCrv", "0,0", "5,5", "10,0", ""});
    const auto id = s.doc.objects().back().id;
    s.type({"ContinueInterpCrv"});
    s.pick(id, 9.5, 0.5);
    s.type({"15,5", "20,0", ""});
    const auto* c = ON_Curve::Cast(s.geo(id));
    CHECK(!s.run.active() && c && s.doc.objects().size() == 1);
    for (const auto& p : {P(0, 0), P(5, 5), P(10, 0), P(15, 5), P(20, 0)}) CHECK(c && off(*c, p) < 1e-9);
    CHECK(c && near(c->PointAtStart(), P(0, 0)) && near(c->PointAtEnd(), P(20, 0)));
    // From the start end too.
    s.type({"ContinueInterpCrv"});
    s.pick(id, 0.2, 0.2);
    s.type({"-5,5", ""});
    const auto* d = ON_Curve::Cast(s.geo(id));
    CHECK(d && near(d->PointAtStart(), P(-5, 5)) && near(d->PointAtEnd(), P(20, 0)) && off(*d, P(5, 5)) < 1e-9);
    // One undo goes back a step.
    s.type({"Undo"});
    CHECK(near(ON_Curve::Cast(s.geo(id))->PointAtStart(), P(0, 0)));
}

// Acceptance 4: CurveThroughPtConvert: the new curve passes the old control points.
TEST(draw_partials_curve_through_pt_convert)
{
    Session s;
    s.type({"Curve", "0,0", "5,10", "10,0", "15,10", ""});
    const auto id = s.doc.objects().back().id;
    const auto cvs = dn::controlPoints(*s.geo(id));
    s.doc.setSelection({id});
    s.type({"CurveThroughPtConvert"});
    const auto* c = ON_Curve::Cast(s.geo(id));
    CHECK(c && cvs.size() == 4);
    for (const auto& p : cvs) CHECK(c && off(*c, p) < 1e-9);
    // A closed one stays closed.
    Session t;
    t.type({"Curve", "0,0", "10,0", "10,10", "0,10", "Close"});
    const auto id2 = t.doc.objects().back().id;
    t.doc.setSelection({id2});
    t.type({"CurveThroughPtConvert"});
    const auto* c2 = ON_Curve::Cast(t.geo(id2));
    CHECK(c2 && c2->IsClosed() && off(*c2, P(10, 10)) < 1e-9);
}

TEST(draw_partials_cull_control_polygon)
{
    CHECK(!dn::cullControlPolygon());  // off by default
    Session s;
    s.type({"CullControlPolygon"});
    CHECK(dn::cullControlPolygon() && s.said.find("is on") != std::string::npos);
    s.type({"CullControlPolygon"});
    CHECK(!dn::cullControlPolygon());
    // A flat surface facing +Z: seen from above, its whole net; from below, none of it.
    ON_PlaneSurface ps(ON_xy_plane);
    ps.SetExtents(0, ON_Interval(0, 10));
    ps.SetExtents(1, ON_Interval(0, 10));
    const ON_3dVector down(0, 0, -1), up(0, 0, 1);
    CHECK(dn::frontControlPolygons(ps, ON_3dPoint::Origin, true, down).size() == 4);
    CHECK(dn::frontControlPolygons(ps, ON_3dPoint::Origin, true, up).empty());
    CHECK(dn::frontControlPolygons(ps, P(5, 5, -20), false, up).empty());
    // Curves keep theirs.
    const ON_LineCurve l(P(0, 0), P(1, 0));
    CHECK(dn::frontControlPolygons(l, ON_3dPoint::Origin, true, up).size() == 1);
}

TEST(draw_partials_show_ends_off)
{
    Session s;
    const auto l = s.line(0, 0, 10, 0);
    dn::keptShowEnds().clear();
    s.doc.setSelection({l});
    s.type({"ShowEnds", ""});
    CHECK(!s.run.active() && dn::keptShowEnds().size() == 1);
    const auto marks = dn::keptEndMarks(s.doc);
    CHECK(marks.size() == 1 && marks[0].dots.size() == 2);
    s.said.clear();
    s.type({"ShowEndsOff"});
    CHECK(dn::keptShowEnds().empty() && dn::keptEndMarks(s.doc).empty() && s.said.find("no longer shown") != std::string::npos);
}

TEST(draw_partials_move_crv)
{
    Session s;
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0, 0), 5)));
    // Not planar: a helix-like curve.
    ON_3dPoint pts[4] = {P(0, 0, 0), P(5, 0, 1), P(5, 5, 2), P(0, 5, 3)};
    ON_NurbsCurve bent(3, false, 4, 4);
    for (int i = 0; i < 4; ++i) bent.SetCV(i, pts[i]);
    bent.MakeClampedUniformKnotVector();
    const auto b = s.doc.add(bent);
    s.doc.setSelection({c, b});
    s.type({"MoveCrv", "5"});
    const auto* a = ON_ArcCurve::Cast(s.geo(c));
    CHECK(!s.run.active() && a && near(a->m_arc.Center(), P(0, 0, 5)));
    CHECK(s.said.find("1 not planar") != std::string::npos);
    CHECK(near(ON_Curve::Cast(s.geo(b))->PointAtStart(), P(0, 0, 0)));
}

TEST(draw_partials_fillet_closed_curve_app_case)
{
    // As checked in the app: a circle drawn with Circle, radius 2.
    Session s;
    s.type({"Circle", "50,0", "5", "Line", "53,0", "70,0"});
    const auto circle = s.doc.objects()[0].id, l = s.doc.objects()[1].id;
    s.type({"Fillet", "2"});
    s.pick(circle, 54.388, 2.397);
    s.pick(l, 62, 0);
    if (s.run.active()) std::printf("  said: %s\n", s.said.c_str());
    CHECK(!s.run.active());
}

TEST(draw_partials_fillet_closed_freeform)
{
    // A closed free-form curve (periodic cubic) and a line through it.
    Session s;
    s.type({"Curve", "0,-6", "6,-6", "6,6", "-6,6", "-6,-6", "Close"});
    const auto loop = s.doc.objects()[0].id;
    const auto l = s.line(2, 0, 20, 0);
    s.type({"Fillet", "1"});
    const auto* c0 = ON_Curve::Cast(s.geo(loop));
    const double t = dn::closestParameter(*c0, P(5, 2));
    const ON_3dPoint at = c0->PointAt(t);
    s.pick(loop, at.x, at.y);
    s.pick(l, 15, 0);
    if (s.run.active()) std::printf("  said: %s\n", s.said.c_str());
    CHECK(!s.run.active());
    const auto* c = ON_Curve::Cast(s.geo(loop));
    CHECK(c && !c->IsClosed() && off(*c, P(-4.5, 0)) < 2);
}
