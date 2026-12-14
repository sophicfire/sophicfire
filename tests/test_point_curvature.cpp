// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Curvature, Radius, Diameter (docs/commands/point_curvature.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/PointCurvature.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said += m + "\n"; }); }
    void click(dn::ObjectId id, const ON_3dPoint& at) { run.input(dn::Input::pickedEdge(id, -1, at)); }
};
}  // namespace

TEST(point_curvature_1_6_radius_diameter)
{
    Session s;
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 2.5)));
    // 1: a circle: its radius, its diameter.
    s.run.typed("Radius");
    s.click(c, P(2.5, 0));
    CHECK(has(s.said, "Radius = 2.500") && !has(s.said, "not an arc"));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    s.said.clear();
    s.run.typed("Diameter");
    s.click(c, P(0, 2.5));
    CHECK(has(s.said, "Diameter = 5.000"));
    s.run.input(dn::Input::enter());

    // 2: an arc drawn as NURBS: still an arc.
    ON_NurbsCurve nc;
    ON_ArcCurve(ON_Arc(ON_Circle(P(20, 0), 4), 2.0)).GetNurbForm(nc);
    const auto n = s.doc.add(nc);
    s.said.clear();
    s.run.typed("Radius");
    s.click(n, nc.PointAt(nc.Domain().Mid()));
    CHECK(has(s.said, "Radius = 4.000") && !has(s.said, "not an arc"));

    // 3: a line then an arc, one curve: the arc's radius.
    ON_PolyCurve pc;
    pc.Append(new ON_LineCurve(P(0, 20), P(10, 20)));
    ON_Arc arc(ON_Circle(ON_Plane(P(10, 23), ON_3dVector::ZAxis), 3), ON_PI / 2);
    arc.Rotate(-ON_PI / 2, ON_3dVector::ZAxis, P(10, 23));
    pc.Append(new ON_ArcCurve(arc));
    const auto poly = s.doc.add(pc);
    s.said.clear();
    s.click(poly, arc.PointAt(arc.Domain().Mid()));
    CHECK(has(s.said, "Radius = 3.000") && !has(s.said, "not an arc"));

    // 4: a free curve: the radius there, said not to be an arc, the same as the curvature at that point.
    ON_3dPoint cv[4] = {P(0, 40), P(5, 46), P(10, 38), P(15, 44)};
    ON_BezierCurve bz(3, false, 4);
    for (int i = 0; i < 4; ++i) bz.SetCV(i, cv[i]);
    ON_NurbsCurve free;
    bz.GetNurbForm(free);
    const auto f = s.doc.add(free);
    const double t = free.Domain().ParameterAt(0.3);
    const double expect = 1 / free.CurvatureAt(t).Length();
    s.said.clear();
    s.click(f, free.PointAt(t));
    char buf[64];
    std::snprintf(buf, sizeof buf, "Radius = %.3f", expect);
    CHECK(has(s.said, buf) && has(s.said, "not an arc"));
    // 5: a line: straight.
    const auto line = s.doc.add(ON_LineCurve(P(0, 60), P(10, 60)));
    s.said.clear();
    s.click(line, P(5, 60));
    CHECK(has(s.said, "straight"));
    s.run.input(dn::Input::enter());

    // 6: three circles one after another, then Enter: three lines.
    Session t3;
    const auto a = t3.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 1)));
    const auto b = t3.doc.add(ON_ArcCurve(ON_Circle(P(10, 0), 2)));
    const auto d = t3.doc.add(ON_ArcCurve(ON_Circle(P(20, 0), 3)));
    t3.run.typed("Radius");
    t3.click(a, P(1, 0));
    t3.click(b, P(12, 0));
    t3.click(d, P(23, 0));
    CHECK(t3.run.active());
    t3.run.input(dn::Input::enter());
    CHECK(!t3.run.active() && has(t3.said, "Radius = 1.000") && has(t3.said, "Radius = 2.000") && has(t3.said, "Radius = 3.000"));
}

TEST(point_curvature_7_10_curvature)
{
    Session s;
    const auto ball = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5))));
    std::unique_ptr<ON_Brep> cylb(ON_BrepCylinder(ON_Cylinder(ON_Circle(P(20, 0, 0), 5), 10), false, false));
    const auto cyl = s.doc.add(*cylb);
    ON_3dPoint c[8] = {P(40, 0, 0), P(50, 0, 0), P(50, 10, 0), P(40, 10, 0), P(40, 0, 10), P(50, 0, 10), P(50, 10, 10), P(40, 10, 10)};
    const auto box = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepBox(c)));
    const bool couldUndo = s.doc.canUndo();
    s.run.typed("Curvature");
    // 7: a ball of radius 5: 5 both ways, Gaussian 1/25.
    const ON_3dPoint onBall = P(5 * std::cos(0.3) * std::cos(0.4), 5 * std::sin(0.3) * std::cos(0.4), 5 * std::sin(0.4));
    s.run.input(dn::Input::pickedFace(ball, 0, onBall));
    CHECK(has(s.said, "Max radius = 5.000") && has(s.said, "Min radius = 5.000") && has(s.said, "Gaussian = 0.04 "));
    // 8: a cylinder of radius 5: 5 one way, flat the other, Gaussian 0.
    s.said.clear();
    s.run.input(dn::Input::pickedFace(cyl, 0, P(25, 0, 4)));
    CHECK(has(s.said, "Max radius = flat") && has(s.said, "Min radius = 5.000") && has(s.said, "Gaussian = 0 "));
    // 9: a plane: flat both ways.
    s.said.clear();
    s.run.input(dn::Input::pickedFace(box, 0, s.doc.find(box)->geometry->BoundingBox().Center()));
    CHECK(has(s.said, "Max radius = flat  Min radius = flat"));
    // A curve too: radius, centre, curvature.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 30), 4)));
    s.said.clear();
    s.run.input(dn::Input::pickedEdge(circle, -1, P(4, 30)));
    CHECK(has(s.said, "Radius = 4.000") && has(s.said, "Center = 0.000, 30.000, 0.000") && has(s.said, "Curvature = 0.25"));
    // The preview under the cursor on the ball: two circles and the normal.
    s.run.setFaceUnderCursor(std::make_pair(std::uint64_t(ball), 0));
    const dn::Preview pv = s.run.preview(onBall);
    CHECK(pv.marks.size() == 3 && !pv.readout.empty());
    s.run.setFaceUnderCursor(std::nullopt);
    // 10: Enter: done, nothing changed.
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.canUndo() == couldUndo);

    // A pole of the ball: degenerate.
    std::unique_ptr<ON_Brep> b(ON_BrepSphere(ON_Sphere(P(0, 0, 0), 5)));
    const ON_Surface& srf = *b->m_F[0].SurfaceOf();
    const dn::SurfaceBend pole = dn::surfaceBendAt(srf, srf.Domain(0).Mid(), srf.Domain(1)[1], false, 10);
    CHECK(pole.degenerate || (pole.ok && std::fabs(pole.kMost - 0.2) < 1e-6));
}
