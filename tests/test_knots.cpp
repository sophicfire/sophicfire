// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// InsertKnot, RemoveKnot and ChangeDegree (docs/commands/knots_degree.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/Document.h"
#include "core/KnotEdit.h"
#include "core/MatchSrf.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    const ON_NurbsCurve* curve(dn::ObjectId id) const { return ON_NurbsCurve::Cast(doc.find(id)->geometry.get()); }
    const ON_Brep* brep(dn::ObjectId id) const { return ON_Brep::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
ON_NurbsCurve wavy(int n = 9)
{
    ON_NurbsCurve c(3, false, 4, n);
    c.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < n; ++i) c.SetCV(i, P(i * 3.0, 4 * std::sin(i * 1.1), std::cos(i * 0.7)));
    return c;
}
ON_NurbsSurface waveSurface(double x0 = 0, int nu = 8, int nv = 7, double amp = 1.0, double phase = 0.3)
{
    ON_NurbsSurface s(3, false, 4, 4, nu, nv);
    s.MakeClampedUniformKnotVector(0, 1.0);
    s.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s.SetCV(i, j, P(x0 + i * 2.0, j * 2.0, amp * std::sin(0.8 * i + 0.9 * j + phase)));
    return s;
}
std::unique_ptr<ON_Brep> brepOf(const ON_NurbsSurface& s)
{
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = new ON_NurbsSurface(s);
    b->Create(made);
    return b;
}
double curveGap(const ON_Curve& a, const ON_Curve& b)
{
    double far = 0;
    for (int i = 0; i <= 400; ++i) {
        const double f = i / 400.0;
        far = std::max(far, a.PointAt(a.Domain().ParameterAt(f)).DistanceTo(b.PointAt(b.Domain().ParameterAt(f))));
    }
    return far;
}
double surfaceGap(const ON_Surface& a, const ON_Surface& b)
{
    double far = 0;
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 40; ++j) {
            const double f = i / 40.0, g = j / 40.0;
            far = std::max(far, a.PointAt(a.Domain(0).ParameterAt(f), a.Domain(1).ParameterAt(g)).DistanceTo(b.PointAt(b.Domain(0).ParameterAt(f), b.Domain(1).ParameterAt(g))));
        }
    return far;
}
}  // namespace

TEST(knots_1_insert_on_a_curve_keeps_the_shape)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.clearSelection();
    s.type({"InsertKnot"});
    CHECK(s.run.active() && s.run.prompt().pickCurve && s.run.prompt().pickFaces);
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(0)));
    const double t = 0.5 * (c0.Knot(4) + c0.Knot(5));
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(t)));
    CHECK(s.curve(id)->CVCount() == 10 && s.run.active());
    CHECK(curveGap(c0, *s.curve(id)) < 1e-9);
    CHECK(s.saidText("Added a knot"));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    s.type({"Undo"});
    CHECK(s.curve(id)->CVCount() == 9);
}

TEST(knots_2_insert_on_a_surface_by_direction)
{
    Session s;
    const auto n0 = waveSurface();
    const auto id = s.doc.add(*brepOf(n0));
    s.doc.clearSelection();
    s.type({"InsertKnot"});
    const ON_3dPoint at = n0.PointAt(n0.Domain(0).ParameterAt(0.47), n0.Domain(1).ParameterAt(0.53));
    s.run.input(dn::Input::pickedFace(id, 0, at));
    CHECK(s.run.prompt().hoverFace.has_value() && s.run.prompt().options[0].value == "U");
    s.run.input(dn::Input::picked(at));
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 9 && n.CVCount(1) == 7);
    s.type({"Direction"});
    s.run.input(dn::Input::picked(at));
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 9 && n.CVCount(1) == 8);
    s.type({"Direction"});
    CHECK(s.run.prompt().options[0].value == "Both");
    const ON_3dPoint other = n0.PointAt(n0.Domain(0).ParameterAt(0.13), n0.Domain(1).ParameterAt(0.77));
    s.run.input(dn::Input::picked(other));
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 10 && n.CVCount(1) == 9);
    CHECK(surfaceGap(n0, n) < 1e-9);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.brep(id)->IsValid());
}

TEST(knots_3_automatic)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"InsertKnot", "Automatic"});
    CHECK(s.curve(id)->CVCount() == 9 + c0.SpanCount() && curveGap(c0, *s.curve(id)) < 1e-9);
    s.run.input(dn::Input::enter());
    const auto n0 = waveSurface();
    const auto b = s.doc.add(*brepOf(n0));
    s.doc.setSelection({b});
    s.type({"InsertKnot", "Automatic", ""});
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(b), n) && n.CVCount(0) == 8 + n0.SpanCount(0) && n.CVCount(1) == 7);
}

TEST(knots_4_on_an_existing_knot_raises_it)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"InsertKnot"});
    const double k = c0.Knot(4);
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(k)));
    CHECK(s.curve(id)->CVCount() == 10 && s.saidText("repeated"));
    CHECK(dn::interiorKnots(*s.curve(id)).size() == dn::interiorKnots(c0).size());
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(k)));
    CHECK(s.curve(id)->CVCount() == 10 && s.saidText("cannot be repeated"));
    CHECK(curveGap(c0, *s.curve(id)) < 1e-9);
}

TEST(knots_5_remove_on_a_curve_is_local)
{
    Session s;
    const auto c0 = wavy(12);
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"RemoveKnot"});
    const double k = c0.Knot(6);
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(k)));
    const auto* c = s.curve(id);
    CHECK(c->CVCount() == 11 && s.saidText("Maximum deviation"));
    bool still = true;
    ON_3dPoint a, b;
    for (int i = 0; i < 2; ++i) {
        c0.GetCV(i, a);
        c->GetCV(i, b);
        still = still && a.DistanceTo(b) == 0;
    }
    for (int i = 10; i < 11; ++i) {
        c0.GetCV(i + 1, a);
        c->GetCV(i, b);
        still = still && a.DistanceTo(b) == 0;
    }
    CHECK(still);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
}

TEST(knots_6_remove_on_a_surface)
{
    Session s;
    const auto n0 = waveSurface();
    const auto id = s.doc.add(*brepOf(n0));
    s.doc.setSelection({id});
    s.type({"RemoveKnot"});
    CHECK(s.run.prompt().options.size() == 1);
    s.type({"Direction"});
    CHECK(s.run.prompt().options[0].value == "V");
    s.type({"Direction"});
    CHECK(s.run.prompt().options[0].value == "U");
    const double k = n0.Knot(0, 5);
    const ON_3dPoint at = n0.PointAt(k, n0.Domain(1).ParameterAt(0.4));
    s.run.input(dn::Input::picked(at));
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 7 && n.CVCount(1) == 7 && s.saidText("Maximum deviation"));
    bool still = true;
    ON_3dPoint a, b;
    for (int j = 0; j < 7; ++j) {
        n0.GetCV(0, j, a);
        n.GetCV(0, j, b);
        still = still && a.DistanceTo(b) == 0;
        n0.GetCV(7, j, a);
        n.GetCV(6, j, b);
        still = still && a.DistanceTo(b) == 0;
    }
    CHECK(still);
}

TEST(knots_7_insert_then_remove_is_the_same_curve)
{
    const auto c0 = wavy();
    ON_NurbsCurve c(c0);
    const double t = 0.5 * (c0.Knot(4) + c0.Knot(5));
    bool raised = true;
    std::string why;
    CHECK(dn::insertKnot(c, t, raised, why) && !raised);
    double dev = 1;
    CHECK(dn::removeKnot(c, t, dev, why));
    CHECK(dev < 1e-9 && c.CVCount() == c0.CVCount() && curveGap(c0, c) < 1e-9);
    bool same = true;
    ON_3dPoint a, b;
    for (int i = 0; i < c.CVCount(); ++i) {
        c0.GetCV(i, a);
        c.GetCV(i, b);
        same = same && a.DistanceTo(b) < 1e-8;
    }
    CHECK(same);
    // A knot of multiplicity 2 goes one copy at a time.
    CHECK(dn::insertKnot(c, c0.Knot(4), raised, why) && raised);
    CHECK(dn::removeKnot(c, c0.Knot(4), dev, why) && dn::interiorKnots(c).size() == dn::interiorKnots(c0).size() && dev < 1e-9);
}

TEST(knots_8_ends_and_the_fewest_points)
{
    ON_NurbsCurve c(wavy());
    double dev = 0;
    std::string why;
    CHECK(!dn::removeKnot(c, c.Domain().Min(), dev, why) && why.find("ends") != std::string::npos);
    ON_NurbsCurve bezier(wavy(4));
    CHECK(!dn::removeKnot(bezier, 0.5 * (bezier.Domain().Min() + bezier.Domain().Max()), dev, why));
    Session s;
    const auto id = s.doc.add(bezier);
    s.doc.setSelection({id});
    s.type({"RemoveKnot"});
    s.run.input(dn::Input::pickedCurve(id, bezier.PointAt(bezier.Domain().Mid())));
    CHECK(s.saidText("no knots") && s.curve(id)->CVCount() == 4);
    bool raised = false;
    CHECK(!dn::insertKnot(c, c.Domain().Max(), raised, why));
}

TEST(knots_9_raising_the_degree_keeps_the_shape)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"ChangeDegree", "5", ""});
    CHECK(!s.run.active() && s.curve(id)->Degree() == 5 && s.curve(id)->CVCount() > 9);
    CHECK(curveGap(c0, *s.curve(id)) < 1e-8);
    const auto n0 = waveSurface();
    const auto b = s.doc.add(*brepOf(n0));
    s.doc.setSelection({b});
    s.type({"ChangeDegree", "UDegree", "4", "VDegree", "5", ""});
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(b), n) && n.Degree(0) == 4 && n.Degree(1) == 5 && surfaceGap(n0, n) < 1e-8);
}

TEST(knots_10_lowering_the_degree_keeps_the_count_and_ends)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"ChangeDegree", "2"});
    CHECK(s.run.active() && s.saidText("Maximum deviation"));
    s.type({"0", "2", ""});
    CHECK(s.saidText("from 1 to 11") && !s.run.active());
    const auto* c = s.curve(id);
    CHECK(c->Degree() == 2 && c->CVCount() == 9);
    CHECK(c->PointAtStart().DistanceTo(c0.PointAtStart()) < 1e-12 && c->PointAtEnd().DistanceTo(c0.PointAtEnd()) < 1e-12);
    CHECK(curveGap(c0, *c) < 2.0);
    ON_NurbsSurface n(waveSurface());
    double dev = 0;
    std::string why;
    CHECK(dn::changeDegree(n, 1, 2, dev, why) && n.Degree(1) == 2 && n.CVCount(1) == 7 && dev > 0);
    CHECK(brepOf(n)->IsValid());
}

TEST(knots_11_weights)
{
    Session s;
    s.type({"Circle", "0,0", "10"});
    const auto id = s.doc.objects().back().id;
    s.doc.setSelection({id});
    s.type({"InsertKnot", "Automatic", ""});
    const auto* c = s.curve(id);
    CHECK(c && c->IsRational());
    bool round = true;
    for (int i = 0; i <= 200; ++i) round = round && std::abs(ON_3dVector(c->PointAt(c->Domain().ParameterAt(i / 200.0))).Length() - 10) < 1e-9;
    CHECK(round);
    ON_NurbsCurve up(*c);
    double dev = 0;
    std::string why;
    CHECK(dn::changeDegree(up, 3, dev, why) && std::abs(ON_3dVector(up.PointAt(up.Domain().ParameterAt(0.37))).Length() - 10) < 1e-9);
    const auto knots = dn::interiorKnots(*c);
    ON_NurbsCurve one(*c);
    CHECK(!dn::removeKnot(one, knots[0], dev, why) && why.find("weights") != std::string::npos);
    ON_NurbsCurve low(*c);
    CHECK(!dn::changeDegree(low, 1, dev, why) && why.find("weights") != std::string::npos);
    s.type({"Sphere", "0,0,0", "5"});
    ON_NurbsSurface ball;
    CHECK(dn::surfaceForm(*s.brep(s.doc.objects().back().id), ball));
    bool raised = false;
    CHECK(dn::insertKnot(ball, 1, ball.Domain(1).ParameterAt(0.41), raised, why));
    CHECK(std::abs(ON_3dVector(ball.PointAt(ball.Domain(0).Mid() * 0.7, ball.Domain(1).ParameterAt(0.3))).Length() - 5) < 1e-9);
}

TEST(knots_12_trimmed_surfaces_keep_their_trims)
{
    Session s;
    s.type({"Plane", "30,0", "50,20"});
    const auto plate = s.doc.objects().back().id;
    const auto cut = s.doc.add(ON_LineCurve(P(29, 21), P(51, -1)));
    s.doc.setSelection({plate});
    s.type({"Split"});
    s.doc.setSelection({cut});
    s.type({""});
    dn::ObjectId piece = 0;
    for (const auto& o : s.doc.objects())
        if (const auto* br = ON_Brep::Cast(o.geometry.get()); br && !br->IsSurface() && br->m_F.Count() == 1) piece = o.id;
    CHECK(piece != 0);
    const auto box0 = s.brep(piece)->BoundingBox();
    const int trims = s.brep(piece)->m_T.Count();
    s.doc.setSelection({piece});
    s.type({"InsertKnot", "Automatic", ""});
    CHECK(s.brep(piece)->IsValid() && s.brep(piece)->m_T.Count() == trims && !s.brep(piece)->IsSurface());
    s.doc.setSelection({piece});
    s.type({"ChangeDegree", "UDegree", "3", ""});
    CHECK(s.brep(piece)->IsValid() && s.brep(piece)->m_T.Count() == trims);
    const auto box1 = s.brep(piece)->BoundingBox();
    CHECK(box0.m_min.DistanceTo(box1.m_min) < 1e-3 && box0.m_max.DistanceTo(box1.m_max) < 1e-3);
}

TEST(knots_13_refusals)
{
    Session s;
    s.type({"Box", "0,0", "10,10", "10"});
    const auto box = s.doc.objects().back().id;
    s.doc.clearSelection();
    s.type({"InsertKnot"});
    s.run.input(dn::Input::pickedFace(box, 0, P(5, 5, 10)));
    CHECK(s.saidText("Explode") && s.run.active());
    s.run.input(dn::Input::escape());
    ON_NurbsCurve loop(3, false, 4, 9);
    loop.MakePeriodicUniformKnotVector(1.0);
    for (int i = 0; i < 6; ++i) loop.SetCV(i, P(10 * std::cos(i), 10 * std::sin(i)));
    for (int i = 6; i < 9; ++i) {
        ON_3dPoint p;
        loop.GetCV(i - 6, p);
        loop.SetCV(i, p);
    }
    CHECK(loop.IsPeriodic());
    const auto id = s.doc.add(loop);
    s.doc.setSelection({id});
    s.said.clear();
    s.type({"RemoveKnot"});
    CHECK(s.saidText("periodic") && s.run.active());
    s.run.input(dn::Input::escape());
}

TEST(knots_14_points_stay_on)
{
    Session s;
    const auto id = s.doc.add(wavy());
    s.doc.setPointsOn(id, true);
    s.doc.setSelection({id});
    s.type({"InsertKnot", "Automatic", ""});
    CHECK(s.doc.pointsOn(id));
    CHECK(int(dn::controlPoints(*s.doc.find(id)->geometry).size()) == s.curve(id)->CVCount());
}

TEST(knots_15_escape_takes_it_all_back)
{
    Session s;
    const auto c0 = wavy();
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"InsertKnot", "Automatic"});
    s.run.input(dn::Input::pickedCurve(id, c0.PointAt(c0.Domain().ParameterAt(0.123))));
    CHECK(s.curve(id)->CVCount() > 9);
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && s.curve(id)->CVCount() == 9);
    // Nothing changed: Enter leaves no step.
    s.doc.setSelection({id});
    s.type({"InsertKnot", ""});
    CHECK(!s.run.active());
}

TEST(knots_16_then_match_is_exact)
{
    // The edge has 6 points, the target 7: one more knot along the edge and the match needs no fitting.
    auto narrow = waveSurface(0, 6, 6, 0.3, 2.0);
    const auto target = brepOf(waveSurface(11, 7, 7, 0.8, 0.5));
    bool raised = false;
    std::string why;
    CHECK(dn::insertKnot(narrow, 1, narrow.Domain(1).ParameterAt(0.5), raised, why));
    const auto srf = brepOf(narrow);
    auto edgeAt = [](const ON_Brep& b, double x) {
        for (int i = 0; i < b.m_E.Count(); ++i)
            if (std::abs(b.m_E[i].PointAtStart().x - x) < 1e-6 && std::abs(b.m_E[i].PointAtEnd().x - x) < 1e-6) return i;
        return -1;
    };
    int added = -1;
    auto m = dn::matchSurface(*srf, edgeAt(*srf, 10), *target, edgeAt(*target, 11), dn::Continuity::Curvature, 0.001, added, why);
    CHECK(m != nullptr && added == 0);
    ON_NurbsSurface n;
    CHECK(m && dn::surfaceForm(*m, n) && n.CVCount(1) == 7);
}

TEST(knots_17_a_box_takes_several_knots)
{
    Session s;
    const auto c0 = wavy(12);
    const auto id = s.doc.add(c0);
    s.doc.setSelection({id});
    s.type({"RemoveKnot"});
    CHECK(int(s.run.prompt().boxGroups.size()) == c0.SpanCount() - 1);
    s.run.input(dn::Input::pickedGroups({1, 3, 5}));
    CHECK(s.curve(id)->CVCount() == 9 && s.saidText("Removed 3 knots"));
    CHECK(s.curve(id)->PointAtStart().DistanceTo(c0.PointAtStart()) < 1e-12 && s.curve(id)->PointAtEnd().DistanceTo(c0.PointAtEnd()) < 1e-12);
    // The box is offered again for what is left.
    CHECK(int(s.run.prompt().boxGroups.size()) == c0.SpanCount() - 4);
    s.run.input(dn::Input::pickedGroups({}));
    CHECK(s.saidText("no knots") && s.curve(id)->CVCount() == 9);
    s.run.input(dn::Input::enter());
    s.type({"Undo"});
    CHECK(s.curve(id)->CVCount() == 12);

    const auto n0 = waveSurface();
    const auto b = s.doc.add(*brepOf(n0));
    s.doc.setSelection({b});
    s.type({"RemoveKnot", "Direction"});
    CHECK(int(s.run.prompt().boxGroups.size()) == n0.SpanCount(1) - 1 && s.run.prompt().boxGroups[0].size() > 2);
    s.run.input(dn::Input::pickedGroups({0, 1}));
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(b), n) && n.CVCount(0) == 8 && n.CVCount(1) == 5);
    s.run.input(dn::Input::enter());
}

TEST(knots_18_window_and_crossing_boxes)
{
    const std::vector<std::vector<ON_3dPoint>> groups = {{P(1, 1)}, {P(5, 5), P(20, 20)}, {P(30, 30)}};
    const dn::Projector flat = [](const ON_3dPoint& p) { return ON_2dPoint(p.x, p.y); };
    CHECK((dn::groupsInRect(groups, flat, ON_2dPoint(0, 0), ON_2dPoint(10, 10), false) == std::vector<int>{0}));
    CHECK((dn::groupsInRect(groups, flat, ON_2dPoint(10, 10), ON_2dPoint(0, 0), true) == std::vector<int>{0, 1}));
}

TEST(knots_19_deleting_control_points_on_a_curve)
{
    Session s;
    const auto c0 = wavy(12);
    const auto id = s.doc.add(c0);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 5);
    s.doc.selectPoint(id, 7);
    s.type({"Delete"});
    CHECK(!s.run.active() && s.doc.find(id) != nullptr && s.curve(id)->CVCount() == 10);
    CHECK(!s.doc.hasSelectedPoints() && s.saidText("Maximum deviation"));
    CHECK(s.curve(id)->PointAtStart().DistanceTo(c0.PointAtStart()) < 1e-12);
    s.type({"Undo"});
    CHECK(s.curve(id)->CVCount() == 12);
    // The ends stay; the others in the same selection still go.
    s.said.clear();
    s.doc.selectPoint(id, 0);
    s.doc.selectPoint(id, 4);
    s.type({"Delete"});
    CHECK(s.curve(id)->CVCount() == 11 && s.saidText("ends cannot"));
    s.said.clear();
    s.doc.selectPoint(id, 0);
    s.type({"Delete"});
    CHECK(s.curve(id)->CVCount() == 11 && s.saidText("ends cannot"));
    // A polyline loses a vertex, exactly there.
    ON_3dPointArray pts;
    for (int i = 0; i < 5; ++i) pts.Append(P(i * 4.0, i % 2 ? 3 : 0));
    const auto line = s.doc.add(ON_PolylineCurve(pts));
    s.doc.setPointsOn(line, true);
    s.doc.selectPoint(line, 2);
    s.type({"Delete"});
    const auto after = dn::controlPoints(*s.doc.find(line)->geometry);
    CHECK(after.size() == 4 && after[1].DistanceTo(P(4, 3)) < 1e-9 && after[2].DistanceTo(P(12, 3)) < 1e-9);
}

TEST(knots_20_deleting_rows_on_a_surface)
{
    Session s;
    const auto n0 = waveSurface();
    const auto id = s.doc.add(*brepOf(n0));
    s.doc.setPointsOn(id, true);
    // One point alone: a surface cannot lose it.
    s.doc.selectPoint(id, 3 + 3 * 8);
    s.type({"Delete"});
    ON_NurbsSurface n;
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 8 && s.saidText("whole row"));
    // A whole column.
    for (int j = 0; j < 7; ++j) s.doc.selectPoint(id, 3 + j * 8);
    s.type({"Delete"});
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 7 && n.CVCount(1) == 7 && s.brep(id)->IsValid());
    s.type({"Undo"});
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 8);
    // The outer row stays.
    s.said.clear();
    for (int j = 0; j < 7; ++j) s.doc.selectPoint(id, j * 8);
    s.type({"Delete"});
    CHECK(dn::surfaceForm(*s.brep(id), n) && n.CVCount(0) == 8 && s.saidText("edges cannot"));
}

TEST(knots_21_selected_objects_still_delete_as_objects)
{
    Session s;
    const auto id = s.doc.add(wavy());
    s.doc.setSelection({id});
    s.type({"Delete"});
    CHECK(s.doc.find(id) == nullptr);
}

TEST(knots_22_the_shading_follows_a_surface_raised_from_degree_1)
{
    // A plateau on a flat sheet, degree 1 raised to 3: fast turns right next to repeated knots.
    ON_NurbsSurface n(3, false, 2, 2, 4, 4);
    n.MakeClampedUniformKnotVector(0, 1.0);
    n.MakeClampedUniformKnotVector(1, 1.0);
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) n.SetCV(i, j, P(i * 15.0, j * 15.0, (i == 1 || i == 2) && (j == 1 || j == 2) ? 10.0 : 0.0));
    double dev = 0;
    std::string why;
    CHECK(dn::changeDegree(n, 0, 3, dev, why) && dn::changeDegree(n, 1, 3, dev, why));
    const std::shared_ptr<const ON_Geometry> g(brepOf(n).release());
    const auto mesh = dn::cachedMesh(g);
    CHECK(mesh != nullptr);
    // The corners of a cell cannot disagree much: across a crease each side has its own normal.
    double worst = 0;
    for (const auto& q : mesh->faces)
        for (int a = 0; a < 4; ++a)
            for (int c = 0; c < 4; ++c)
                worst = std::max(worst, std::acos(std::min(1.0, mesh->normals[size_t(q[size_t(a)])] * mesh->normals[size_t(q[size_t(c)])])) * 180 / ON_PI);
    CHECK(worst < 40);  // 46 when the points on the creases along the grid were shared by both sides
}
