// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// InsertControlPoint, RemoveControlPoint, InsertEditPoint, InsertKink (docs/commands/control_point_edit.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/ControlPointEdit.h"
#include "core/CurveMath.h"
#include "core/KnotEdit.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_NurbsCurve sixPoints()
{
    const std::vector<ON_3dPoint> pts = {P(0, 0), P(5, 4), P(10, 2), P(15, 7), P(20, 3), P(25, 6)};
    ON_NurbsCurve n(3, false, 4, 6);
    ON_MakeClampedUniformKnotVector(4, 6, n.m_knot, 1.0);
    for (int i = 0; i < 6; ++i) n.SetCV(i, pts[size_t(i)]);
    return n;
}

const ON_NurbsCurve* curveOf(const dn::Document& doc, dn::ObjectId id)
{
    const auto* o = doc.find(id);
    return o ? ON_NurbsCurve::Cast(o->geometry.get()) : nullptr;
}

ON_3dPoint cv(const ON_NurbsCurve& n, int i)
{
    ON_3dPoint p;
    n.GetCV(i, p);
    return p;
}

// How far the two curves are apart: points of `b` measured to `a`.
double shapeDifference(const ON_Curve& a, const ON_Curve& b)
{
    double worst = 0;
    for (int i = 0; i <= 300; ++i) {
        const ON_3dPoint p = b.PointAt(b.Domain().ParameterAt(i / 300.0));
        worst = std::max(worst, a.PointAt(dn::closestParameter(a, p)).DistanceTo(p));
    }
    return worst;
}

std::unique_ptr<ON_Brep> wavy()
{
    ON_NurbsSurface s(3, false, 4, 4, 5, 5);
    ON_MakeClampedUniformKnotVector(4, 5, s.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, 5, s.m_knot[1], 1.0);
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j) s.SetCV(i, j, P(10.0 * i, 10.0 * j, 3 * std::sin(i * 1.3) * std::cos(j * 0.9)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

}  // namespace

TEST(control_point_edit_1_insert_edit_point)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve before = sixPoints();
    const auto id = doc.add(before);
    const ON_3dPoint at = before.PointAt(1.37);
    run.typed("InsertEditPoint");
    run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
    run.input(dn::Input::pickedCurve(id, at));
    run.input(dn::Input::enter());
    const auto* c = curveOf(doc, id);
    CHECK(c && c->CVCount() == 7);
    if (!c) return;
    CHECK(shapeDifference(before, *c) < 1e-9 && shapeDifference(*c, before) < 1e-9);
    CHECK(dn::knotMultiplicityAt(*c, 1.37) == 1 && c->PointAt(1.37).DistanceTo(at) < 1e-12);
    CHECK(doc.pointsOn(id));
}

TEST(control_point_edit_2_insert_kink)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve before = sixPoints();
    const auto id = doc.add(before);
    doc.setSelection({id});
    run.typed("InsertKink");
    run.input(dn::Input::pickedCurve(id, before.PointAt(1.5)));
    run.input(dn::Input::enter());
    const auto* c = curveOf(doc, id);
    CHECK(c && c->CVCount() == 9);
    if (!c) return;
    CHECK(dn::knotMultiplicityAt(*c, 1.5) == 3);
    CHECK(shapeDifference(before, *c) < 1e-9 && shapeDifference(*c, before) < 1e-9);
    // The control point the curve now passes through at the kink: pulled away, the curve turns sharply there.
    int k = -1;
    for (int i = 0; i < c->CVCount(); ++i)
        if (cv(*c, i).DistanceTo(c->PointAt(1.5)) < 1e-9) k = i;
    CHECK(k > 0);
    if (k <= 0) return;
    ON_NurbsCurve pulled = *c;
    pulled.SetCV(k, cv(*c, k) + ON_3dVector(0, 6, 0));
    ON_3dPoint p;
    ON_3dVector dl, dr;
    pulled.Ev1Der(1.5, p, dl, -1);
    pulled.Ev1Der(1.5, p, dr, 1);
    dl.Unitize();
    dr.Unitize();
    CHECK(p.DistanceTo(cv(*c, k) + ON_3dVector(0, 6, 0)) < 1e-9);
    CHECK(dl * dr < 0.9);  // a corner of more than 25 degrees
    // Again at the same place: refused.
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    run.typed("InsertKink");
    run.input(dn::Input::pickedCurve(id, before.PointAt(0.2)));
    run.input(dn::Input::pickedCurve(id, before.PointAt(1.5)));
    CHECK(said.find("There is a kink there already.") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(control_point_edit_3_insert_control_point)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve before = sixPoints();
    const auto id = doc.add(before);
    // On the third side (control points 3 to 4), a third of the way along.
    const ON_3dPoint at = cv(before, 2) + (1.0 / 3) * (cv(before, 3) - cv(before, 2));
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
    run.input(dn::Input::picked(at + ON_3dVector(0, 0, 0.2)));  // a little off the polygon still finds it
    run.input(dn::Input::enter());
    const auto* c = curveOf(doc, id);
    CHECK(c && c->CVCount() == 7);
    if (!c) return;
    const double size = before.BoundingBox().Diagonal().Length();
    CHECK(shapeDifference(before, *c) < 0.01 * size && shapeDifference(*c, before) < 0.01 * size);
    CHECK(shapeDifference(before, *c) < 1e-9);  // in fact exactly the same
    CHECK(cv(*c, 3).DistanceTo(at) < 1e-9);    // the new point where clicked
    CHECK(cv(*c, 0).DistanceTo(cv(before, 0)) < 1e-12 && cv(*c, 6).DistanceTo(cv(before, 5)) < 1e-12);
    // A rational curve: the new point still lands where clicked.
    ON_NurbsCurve r = before;
    r.MakeRational();
    r.SetWeight(2, 2.0);
    r.SetWeight(3, 0.5);
    ON_3dPoint a, b;
    r.GetCV(2, a);
    r.GetCV(3, b);
    const ON_3dPoint rat = a + 0.6 * (b - a);
    int index = 0;
    std::string why;
    ON_NurbsCurve r2 = r;
    CHECK(dn::insertControlPoint(r2, rat, index, why) && index == 3);
    ON_3dPoint got;
    r2.GetCV(3, got);
    CHECK(got.DistanceTo(rat) < 1e-9 && shapeDifference(r, r2) < 1e-9);
    // On a control point itself: refused.
    ON_NurbsCurve r3 = before;
    CHECK(!dn::insertControlPoint(r3, cv(before, 2), index, why) && why.find("away from its points") != std::string::npos);
}

TEST(control_point_edit_4_remove_control_point)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const ON_NurbsCurve before = sixPoints();
    const auto id = doc.add(before);
    run.typed("RemoveControlPoint");
    run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
    run.input(dn::Input::picked(cv(before, 0) + ON_3dVector(0.2, 0.1, 0)));  // the start: refused
    CHECK(said.find("The control points at the ends cannot be deleted.") != std::string::npos);
    run.input(dn::Input::picked(cv(before, 2) + ON_3dVector(0.2, -0.1, 0)));
    CHECK(said.find("Removed a control point.") != std::string::npos);
    run.input(dn::Input::enter());
    const auto* c = curveOf(doc, id);
    CHECK(c && c->CVCount() == 5);
    if (c) CHECK(c->PointAtStart().DistanceTo(P(0, 0)) < 1e-12 && c->PointAtEnd().DistanceTo(P(25, 6)) < 1e-12);
    // Down to degree + 1 points: no more can go.
    said.clear();
    run.typed("RemoveControlPoint");
    run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
    run.input(dn::Input::picked(P(10, 3)));
    run.input(dn::Input::picked(P(10, 3)));
    CHECK(curveOf(doc, id) && curveOf(doc, id)->CVCount() == 4);
    CHECK(said.find("There are no more control points that can be deleted.") != std::string::npos);
    run.input(dn::Input::enter());
}

TEST(control_point_edit_5_surface_rows)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto b = wavy();
    const auto id = doc.add(*b);
    auto form = [&](ON_NurbsSurface& n) { return dn::surfaceForm(*ON_Brep::Cast(doc.find(id)->geometry.get()), n); };
    ON_NurbsSurface n0;
    form(n0);
    ON_3dPoint a, c;
    n0.GetCV(1, 2, a);
    n0.GetCV(2, 2, c);
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedFace(id, 0, P(15, 15)));
    CHECK(run.promptLine().find("Direction=U") != std::string::npos);
    run.input(dn::Input::picked(0.5 * (a + c)));
    run.input(dn::Input::enter());
    ON_NurbsSurface n1;
    CHECK(form(n1) && n1.CVCount(0) == 6 && n1.CVCount(1) == 5);
    double worst = 0;
    for (int i = 0; i <= 10; ++i)
        for (int j = 0; j <= 10; ++j) {
            const double u = n0.Domain(0).ParameterAt(i / 10.0), v = n0.Domain(1).ParameterAt(j / 10.0);
            worst = std::max(worst, n0.PointAt(u, v).DistanceTo(n1.PointAt(u, v)));
        }
    CHECK(worst < 1e-9);
    ON_3dPoint added;
    n1.GetCV(2, 2, added);
    CHECK(added.DistanceTo(0.5 * (a + c)) < 1e-9);
    // Both ways, kept for the next run.
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedFace(id, 0, P(15, 15)));
    run.input(dn::Input::typed("Direction"));
    run.input(dn::Input::typed("Direction"));
    run.input(dn::Input::picked(P(25, 25, 0)));
    run.input(dn::Input::enter());
    ON_NurbsSurface n2;
    CHECK(form(n2) && n2.CVCount(0) == 7 && n2.CVCount(1) == 6);
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedFace(id, 0, P(15, 15)));
    CHECK(run.promptLine().find("Direction=Both") != std::string::npos);
    run.input(dn::Input::typed("Direction"));  // back to U, but Escape keeps Both
    run.input(dn::Input::escape());
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedFace(id, 0, P(15, 15)));
    CHECK(run.promptLine().find("Direction=Both") != std::string::npos);
    run.input(dn::Input::typed("Direction"));
    run.input(dn::Input::picked(P(5, 5)));
    run.input(dn::Input::enter());  // U again, finished: kept
    run.typed("InsertControlPoint");
    run.input(dn::Input::pickedFace(id, 0, P(15, 15)));
    CHECK(run.promptLine().find("Direction=U") != std::string::npos);
    run.input(dn::Input::escape());
}

TEST(control_point_edit_6_three_places_undo_escape)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve before = sixPoints();
    const auto id = doc.add(before);
    run.typed("InsertEditPoint");
    run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
    for (double t : {0.5, 1.5, 2.5}) run.input(dn::Input::pickedCurve(id, before.PointAt(t)));
    run.input(dn::Input::enter());
    CHECK(curveOf(doc, id) && curveOf(doc, id)->CVCount() == 9);
    // One Undo takes all three away.
    run.typed("Undo");
    CHECK(curveOf(doc, id) && curveOf(doc, id)->CVCount() == 6);
    // Escape after clicks: nothing changed, and the points shown as before (off).
    doc.setPointsOn(id, false);
    for (const char* cmd : {"InsertKink", "InsertControlPoint", "RemoveControlPoint", "InsertEditPoint"}) {
        run.typed(cmd);
        run.input(dn::Input::pickedCurve(id, P(0.1, 0.1)));
        run.input(dn::Input::pickedCurve(id, before.PointAt(1.2)));
        run.input(dn::Input::picked(cv(before, 3) + ON_3dVector(0.01, 0, 0)));
        run.input(dn::Input::escape());
        const auto* c = curveOf(doc, id);
        CHECK(c && c->CVCount() == 6 && shapeDifference(before, *c) < 1e-12);
        CHECK(!doc.pointsOn(id));
    }
}
