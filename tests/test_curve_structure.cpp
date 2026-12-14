// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MakeUniform, MakePeriodic, MakeNonPeriodic (docs/commands/curve_structure.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/CurveStructure.h"
#include "core/commands/CurveStructureCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A cubic with uneven knots.
ON_NurbsCurve uneven()
{
    const std::vector<ON_3dPoint> pts = {P(0, 0), P(5, 4), P(10, 2), P(15, 7), P(20, 3), P(25, 6), P(30, 0)};
    ON_NurbsCurve n(3, false, 4, 7);
    const double k[] = {0, 0, 0, 1, 1.5, 4, 9, 9, 9};
    for (int i = 0; i < n.KnotCount(); ++i) n.m_knot[i] = k[i];
    for (int i = 0; i < 7; ++i) n.SetCV(i, pts[size_t(i)]);
    return n;
}

// A closed cubic with a corner at its seam (clamped, first point = last).
ON_NurbsCurve closedWithCorner()
{
    const std::vector<ON_3dPoint> pts = {P(0, 0), P(10, -2), P(14, 8), P(6, 14), P(-4, 9), P(-3, 2), P(0, 0)};
    ON_NurbsCurve n(3, false, 4, 7);
    ON_MakeClampedUniformKnotVector(4, 7, n.m_knot, 1.0);
    for (int i = 0; i < 7; ++i) n.SetCV(i, pts[size_t(i)]);
    return n;
}

// A periodic cubic through eight points of a circle (a "periodic circle").
ON_NurbsCurve periodicCircle()
{
    ON_3dPoint pts[8];
    for (int i = 0; i < 8; ++i) pts[i] = P(10 * std::cos(i * ON_PI / 4), 10 * std::sin(i * ON_PI / 4));
    ON_NurbsCurve n;
    n.CreatePeriodicUniformNurbs(3, 4, 8, pts, 1.0);
    return n;
}

double sameShape(const ON_Curve& a, const ON_Curve& b)
{
    return std::max(dn::shapeDeviation(a, b), dn::shapeDeviation(b, a));
}

ON_3dVector tangentAt(const ON_Curve& c, double t, int side)
{
    ON_3dPoint p;
    ON_3dVector d1;
    c.Ev1Der(t, p, d1, side);
    d1.Unitize();
    return d1;
}

const ON_NurbsCurve* curveOf(const dn::Document& doc, dn::ObjectId id)
{
    const auto* o = doc.find(id);
    return o ? ON_NurbsCurve::Cast(o->geometry.get()) : nullptr;
}

void resetOptions()
{
    dn::CurveStructureCommand::rememberedDirection() = 0;
    dn::CurveStructureCommand::rememberedSmooth() = true;
}

}  // namespace

TEST(curve_structure_1_make_uniform)
{
    const ON_NurbsCurve c = uneven();
    auto r = dn::makeUniform(c, 0.001);
    const auto* u = ON_NurbsCurve::Cast(r.geometry.get());
    CHECK(u != nullptr);
    if (!u) return;
    CHECK(u->CVCount() == 7 && u->Degree() == 3);
    for (int i = 0; i < 7; ++i) {
        ON_3dPoint a, b;
        c.GetCV(i, a);
        u->GetCV(i, b);
        CHECK(a.DistanceTo(b) < 1e-12);
    }
    // Even knots, ends still clamped, same range.
    const double step = u->m_knot[3] - u->m_knot[2];
    for (int i = 3; i <= 6; ++i) CHECK(std::fabs(u->m_knot[i] - u->m_knot[i - 1] - step) < 1e-12);
    CHECK(u->IsClamped(2));
    CHECK(u->Domain() == c.Domain());
    CHECK(r.deviation > 0.01);

    // Through the command: the message says how far.
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m; });
    const auto id = doc.add(c);
    doc.setSelection({id});
    run.typed("MakeUniform");
    CHECK(!run.active());
    CHECK(said.find("Maximum deviation") != std::string::npos);
    // 7 points of a cubic: 4 spans over 0..9.
    CHECK(curveOf(doc, id) && std::fabs(curveOf(doc, id)->m_knot[4] - curveOf(doc, id)->m_knot[3] - 2.25) < 1e-12);
}

TEST(curve_structure_2_periodic_smooth)
{
    const ON_NurbsCurve c = closedWithCorner();
    // The corner: tangents either side of the seam differ.
    CHECK(tangentAt(c, c.Domain().Min(), 1) * tangentAt(c, c.Domain().Max(), -1) < 0.99);
    auto r = dn::makePeriodic(c, 0, true, 0.001);
    const auto* p = ON_NurbsCurve::Cast(r.geometry.get());
    CHECK(p && p->IsPeriodic());
    if (!p) return;
    CHECK(p->CVCount() - p->Degree() == 6);  // the repeated point once
    const ON_Interval d = p->Domain();
    CHECK(tangentAt(*p, d.Min(), 1) * tangentAt(*p, d.Max(), -1) > 1 - 1e-9);
    CHECK(r.deviation > 0);

    // A circle (doubled knots): the knots kept, it stays close to a circle (changes near the seam only).
    ON_NurbsCurve circle;
    ON_Circle(ON_xy_plane, 10).GetNurbForm(circle);
    auto rc = dn::makePeriodic(circle, 0, true, 0.001);
    const auto* pc = ON_NurbsCurve::Cast(rc.geometry.get());
    CHECK(pc && pc->IsPeriodic() && pc->IsValid());
    CHECK(rc.deviation < 0.5);
    if (pc) CHECK(pc->PointAt(pc->Domain().ParameterAt(0.5)).DistanceTo(ON_3dPoint(-10, 0, 0)) < 0.05);
}

TEST(curve_structure_3_periodic_not_smooth)
{
    // A seam smooth in its parameters (a periodic curve clamped there): Smooth=No writes it periodic, the same shape.
    ON_NurbsCurve smoothSeam = periodicCircle();
    smoothSeam.ClampEnd(2);
    CHECK(!smoothSeam.IsPeriodic() && smoothSeam.IsClosed());
    auto r = dn::makePeriodic(smoothSeam, 0, false, 0.001);
    const auto* p = ON_NurbsCurve::Cast(r.geometry.get());
    CHECK(p && p->IsPeriodic() && p->IsValid());
    if (p) {
        CHECK(sameShape(smoothSeam, *p) < 1e-9);
        CHECK(r.deviation == 0);
        CHECK(p->Domain() == smoothSeam.Domain());
        for (double t = 0; t <= 8; t += 0.25) CHECK(smoothSeam.PointAt(t).DistanceTo(p->PointAt(t)) < 1e-9);
    }

    // A corner at the seam cannot stay in a periodic curve (it is smooth there): refused with the reason, unchanged.
    const ON_NurbsCurve c = closedWithCorner();
    auto corner = dn::makePeriodic(c, 0, false, 0.001);
    CHECK(!corner.geometry && corner.why.find("Smooth=Yes") != std::string::npos);
    // So is a rational circle (its seam knot is doubled: smooth in shape, not in its numbers).
    ON_NurbsCurve circle;
    ON_Circle(ON_xy_plane, 5).GetNurbForm(circle);
    CHECK(!dn::makePeriodic(circle, 0, false, 0.001).geometry);

    // Through the command: nothing changes, the reason is said.
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m; });
    const auto id = doc.add(c);
    doc.setSelection({id});
    run.typed("MakePeriodic");
    run.typed("Smooth");
    run.input(dn::Input::enter());
    CHECK(said.find("Smooth=Yes") != std::string::npos);
    CHECK(curveOf(doc, id) && sameShape(c, *curveOf(doc, id)) < 1e-12 && !curveOf(doc, id)->IsPeriodic());
    resetOptions();
}

TEST(curve_structure_4_non_periodic)
{
    const ON_NurbsCurve c = periodicCircle();
    CHECK(c.IsPeriodic());
    auto r = dn::makeNonPeriodic(c, 0.001);
    const auto* n = ON_NurbsCurve::Cast(r.geometry.get());
    CHECK(n && !n->IsPeriodic() && n->IsClosed());
    if (!n) return;
    CHECK(sameShape(c, *n) < 1e-9);
    CHECK(n->CVCount() > c.CVCount() - c.Degree());  // more control points than the 8 shown
    CHECK(r.deviation == 0);
    // Not periodic: says so.
    auto again = dn::makeNonPeriodic(*n, 0.001);
    CHECK(!again.geometry && again.why.find("not periodic") != std::string::npos);
    // Round trip: periodic (not smooth) and back keep the shape.
    auto back = dn::makePeriodic(*n, 0, false, 0.001);
    const auto* b = ON_NurbsCurve::Cast(back.geometry.get());
    CHECK(b && b->IsPeriodic() && sameShape(c, *b) < 1e-9);
}

TEST(curve_structure_5_open_curve_refused)
{
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m; });
    const ON_NurbsCurve c = uneven();
    const auto id = doc.add(c);
    doc.setSelection({id});
    run.typed("MakePeriodic");
    CHECK(run.promptLine().find("Smooth=Yes") != std::string::npos);
    CHECK(run.promptLine().find("Direction") == std::string::npos);  // curves only
    run.input(dn::Input::enter());
    CHECK(!run.active());
    CHECK(said.find("Only closed curves") != std::string::npos);
    const auto* now = curveOf(doc, id);
    CHECK(now && sameShape(c, *now) < 1e-12 && !doc.canUndo());
}

TEST(curve_structure_6_cylinder_periodic_u)
{
    resetOptions();
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> b(ON_BrepCylinder(cyl, false, false));
    CHECK(b && b->m_F.Count() == 1);
    if (!b) return;
    ON_NurbsSurface before;
    b->m_F[0].SurfaceOf()->GetNurbForm(before);
    const int closedDir = before.IsClosed(0) ? 0 : 1;
    CHECK(before.IsClosed(closedDir) && !before.IsPeriodic(closedDir));
    dn::Document doc;
    dn::CommandRunner run(doc);
    const auto id = doc.add(*b);
    doc.setSelection({id});
    run.typed("MakePeriodic");
    CHECK(run.promptLine().find("Direction=U") != std::string::npos);
    if (closedDir == 1) run.typed("V");
    run.input(dn::Input::enter());
    const auto* nb = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(nb && nb->IsValid());
    ON_NurbsSurface after;
    CHECK(nb && nb->m_F[0].SurfaceOf()->GetNurbForm(after) && after.IsPeriodic(closedDir));
    CHECK(!after.IsPeriodic(1 - closedDir));
    // Back to clamped (exact), then Smooth=No writes it periodic again with the same shape.
    if (nb) {
        auto np = dn::makeNonPeriodic(*nb, 0.001);
        const auto* clamped = ON_Brep::Cast(np.geometry.get());
        ON_NurbsSurface cs;
        CHECK(clamped && clamped->IsValid() && clamped->m_F[0].SurfaceOf()->GetNurbForm(cs) && !cs.IsPeriodic(closedDir));
        CHECK(clamped && dn::shapeDeviation(after, cs) < 1e-9);
        if (clamped) {
            auto exact = dn::makePeriodic(*clamped, closedDir, false, 0.001);
            const auto* eb = ON_Brep::Cast(exact.geometry.get());
            ON_NurbsSurface es;
            CHECK(eb && eb->IsValid() && eb->m_F[0].SurfaceOf()->GetNurbForm(es) && es.IsPeriodic(closedDir));
            CHECK(eb && dn::shapeDeviation(cs, es) < 1e-9);
        }
    }
    // The rational cylinder itself with Smooth=No: refused (its seam is not smooth in its numbers).
    CHECK(!dn::makePeriodic(*b, closedDir, false, 0.001).geometry);
    // MakeUniform on a surface keeps its control points.
    auto u = dn::makeUniform(*b, 0.001);
    CHECK(u.geometry && ON_Brep::Cast(u.geometry.get())->IsValid());
    resetOptions();
}

TEST(curve_structure_7_undo_and_escape)
{
    resetOptions();
    dn::Document doc;
    dn::CommandRunner run(doc);
    const ON_NurbsCurve c = closedWithCorner();
    const auto id = doc.add(c);
    doc.setSelection({id});
    run.typed("MakePeriodic");
    run.input(dn::Input::enter());
    CHECK(curveOf(doc, id) && curveOf(doc, id)->IsPeriodic());
    run.typed("Undo");
    CHECK(curveOf(doc, id) && !curveOf(doc, id)->IsPeriodic() && sameShape(c, *curveOf(doc, id)) < 1e-12);

    // Escape at the options: nothing changes, Smooth not remembered.
    doc.setSelection({id});
    run.typed("MakePeriodic");
    run.typed("Smooth");
    CHECK(run.promptLine().find("Smooth=No") != std::string::npos);
    run.input(dn::Input::escape());
    CHECK(curveOf(doc, id) && !curveOf(doc, id)->IsPeriodic());
    CHECK(dn::CurveStructureCommand::rememberedSmooth());

    // Nothing selected: asks; Esc does nothing.
    doc.clearSelection();
    for (const char* cmd : {"MakeUniform", "MakePeriodic", "MakeNonPeriodic"}) {
        run.typed(cmd);
        CHECK(run.active());
        run.input(dn::Input::escape());
        CHECK(curveOf(doc, id) && sameShape(c, *curveOf(doc, id)) < 1e-12);
    }
    resetOptions();
}
