// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Radius, diameter and angle dimensions (docs/commands/dim_radial_angle.md, section 5).
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "core/CommandRunner.h"
#include "core/Dimension.h"
#include "core/Document.h"
#include "core/File3dm.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const ON_DimStyle& St() { return dn::defaultDimStyle(); }
}  // namespace

TEST(dim_radial_core)
{
    const ON_Circle c(P(0, 0), 12.5);
    auto r = dn::makeRadialDimension(false, c, P(20, 10));
    CHECK(r && std::abs(r->Measurement() - 12.5) < 1e-9);
    if (r) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*r, St());
        CHECK(dr.text == "R12.50" && dr.arrows.size() == 1);
        CHECK(std::abs(dr.arrows[0][0].DistanceTo(P(0, 0)) - 12.5) < 1e-9);  // the arrow on the circle
    }
    auto d = dn::makeRadialDimension(true, c, P(20, 10));
    CHECK(d && std::abs(d->Measurement() - 25) < 1e-9);
    if (d) {
        const dn::DimDrawing dr = dn::anyDimensionDrawing(*d, St());
        CHECK(dr.text == "\xE2\x8C\x80" "25.00" && dr.arrows.size() == 2);
        // The line passes through the centre.
        const ON_Line l(dr.lines[0][0], dr.lines[0][1]);
        double t = 0;
        l.ClosestPointTo(P(0, 0), &t);
        CHECK(l.PointAt(t).DistanceTo(P(0, 0)) < 1e-9);
    }
    // An arc's circle; a spline's circle of curvature.
    ON_Circle got;
    const ON_ArcCurve quarter(ON_Arc(ON_Circle(P(5, 5), 10), ON_Interval(0, ON_PI / 2)));
    CHECK(dn::circleAt(quarter, P(15, 5), got) && std::abs(got.radius - 10) < 1e-9);
    ON_NurbsCurve spline;
    ON_3dPointArray cv;
    for (const auto& p : {P(0, 0), P(10, 8), P(20, -3), P(30, 5)}) cv.Append(p);
    spline.CreateClampedUniformNurbs(3, 4, cv.Count(), cv.Array());
    ON_3dPoint p;
    ON_3dVector d1, d2, tan, k;
    spline.Ev2Der(0.4 * spline.Domain().Max(), p, d1, d2);
    ON_EvCurvature(d1, d2, tan, k);
    CHECK(dn::circleAt(spline, p, got) && std::abs(got.radius - 1 / k.Length()) < 1e-6);
    // Straight: none.
    CHECK(!dn::circleAt(ON_LineCurve(P(0, 0), P(10, 0)), P(5, 0), got));
    // Scaled twice: the numbers double.
    if (r) {
        r->Transform(ON_Xform::DiagonalTransformation(2.0));
        CHECK(std::abs(r->Measurement() - 25) < 1e-9);
    }
}

TEST(dim_angle_core)
{
    // Two lines from the origin, 45 degrees apart.
    const ON_Line a(P(0, 0), P(20, 0)), b(P(0, 0), P(20 * std::cos(ON_PI / 4), 20 * std::sin(ON_PI / 4)));
    auto inside = dn::makeAngleDimension(a, P(15, 0), b, b.PointAt(0.75), P(10, 3));
    CHECK(inside && std::abs(inside->Measurement() * 180 / ON_PI - 45) < 1e-9);
    if (inside) {
        CHECK(dn::anyDimensionDrawing(*inside, St()).text == "45.00\xC2\xB0");
    }
    // The arc on the other side of b (outside the 45): the 135 between b and a's other side.
    auto outside = dn::makeAngleDimension(a, P(-15, 0), b, b.PointAt(0.75), P(-2, 8));
    CHECK(outside && std::abs(outside->Measurement() * 180 / ON_PI - 135) < 1e-9);
    // A polyline corner (testfiles/标注/20261110-213702): between, beside and behind its two segments.
    {
        const ON_3dPoint v(-254.335, -8.63416, 0), e1(27.5795, 137.675, 0), e2(-4.78666, -192.556, 0);
        const ON_Line s1(e1, v), s2(v, e2);
        ON_3dVector u1 = e1 - v, u2 = e2 - v;
        u1.Unitize();
        u2.Unitize();
        const double want = std::acos(u1 * u2) * 180 / ON_PI;
        auto front = dn::makeAngleDimension(s1, s1.PointAt(0.5), s2, s2.PointAt(0.5), P(-2.546, -43.44));
        CHECK(front && std::abs(front->Measurement() * 180 / ON_PI - want) < 1e-6);
        // The two segments meet at the vertex (a polyline's corner): behind both is the angle over 180.
        auto reflex = dn::makeAngleDimension(s1, s1.PointAt(0.6), s2, s2.PointAt(0.3), P(-323.3, -34.06));
        CHECK(reflex && std::abs(reflex->Measurement() * 180 / ON_PI - (360 - want)) < 1e-6);
        if (reflex) {
            CHECK(dn::anyDimensionDrawing(*reflex, St()).text == "296.18\xC2\xB0");
            double a0 = 0, a1 = 0, am = 0;
            CHECK(reflex->GetAngles(&a0, &a1, &am));
            const ON_Plane& pl = reflex->Plane();
            const ON_3dPoint c = pl.PointAt(reflex->CenterPoint().x, reflex->CenterPoint().y);
            const ON_3dPoint mid = c + reflex->Radius() * (std::cos(am) * pl.xaxis + std::sin(am) * pl.yaxis);
            CHECK(mid.x < v.x);
        }
        // Beside one segment, past the other: the angle that makes 180 with it.
        auto beside = dn::makeAngleDimension(s1, s1.PointAt(0.6), s2, s2.PointAt(0.3), P(-200, 120));
        CHECK(beside && std::abs(beside->Measurement() * 180 / ON_PI - (180 - want)) < 1e-6);
        // Whole lines crossing at the vertex: behind it is the angle opposite, the same size.
        const ON_Line x1(v + 2 * (v - e1), e1), x2(v + 2 * (v - e2), e2);
        auto behind = dn::makeAngleDimension(x1, e1, x2, e2, P(-323.3, -34.06));
        CHECK(behind && std::abs(behind->Measurement() * 180 / ON_PI - want) < 1e-6);
        if (behind) {
            // The arc is drawn behind the vertex, through the arc point.
            CHECK(std::abs(behind->Radius() - P(-323.3, -34.06).DistanceTo(v)) < 1e-3);
            double a0 = 0, a1 = 0, am = 0;
            CHECK(behind->GetAngles(&a0, &a1, &am));
            const ON_Plane& pl = behind->Plane();
            const ON_3dPoint c = pl.PointAt(behind->CenterPoint().x, behind->CenterPoint().y);
            const ON_3dPoint mid = c + behind->Radius() * (std::cos(am) * pl.xaxis + std::sin(am) * pl.yaxis);
            CHECK(mid.x < v.x);
        }
        auto points = dn::makePointsAngleDimension(v, e1, e2, P(-323.3, -34.06));
        CHECK(points && std::abs(points->Measurement() * 180 / ON_PI - (360 - want)) < 1e-6);
    }
    // Parallel: none.
    CHECK(!dn::makeAngleDimension(a, P(10, 0), ON_Line(P(0, 5), P(20, 5)), P(10, 5), P(10, 2)));
    // From points: 90.
    auto right = dn::makePointsAngleDimension(P(0, 0), P(10, 0), P(0, 10), P(5, 5));
    CHECK(right && std::abs(right->Measurement() * 180 / ON_PI - 90) < 1e-9);
    // An arc of 60.
    auto arc = dn::makeArcAngleDimension(ON_Arc(ON_Circle(P(0, 0), 10), ON_Interval(0, ON_PI / 3)), ON_3dPoint::UnsetPoint);
    CHECK(arc && std::abs(arc->Measurement() * 180 / ON_PI - 60) < 1e-9);
    // Scaling keeps the angle.
    if (right) {
        right->Transform(ON_Xform::DiagonalTransformation(2.0));
        CHECK(std::abs(right->Measurement() * 180 / ON_PI - 90) < 1e-9);
    }
}

namespace {
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session() { run.onMessage([this](const std::string& m) { said = m; }); }
    template <class T> std::vector<const T*> all() const
    {
        std::vector<const T*> out;
        for (const auto& o : doc.objects())
            if (const auto* d = T::Cast(o.geometry.get())) out.push_back(d);
        return out;
    }
};
}  // namespace

TEST(dim_radial_angle_commands)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 12.5)));
    s.run.typed("DimRadius");
    s.run.input(dn::Input::pickedCurve(circle, P(12.5, 0)));
    s.run.typed("20,10,0");
    CHECK(!s.run.active() && s.all<ON_DimRadial>().size() == 1 && std::abs(s.all<ON_DimRadial>()[0]->Measurement() - 12.5) < 1e-9);
    s.run.typed("DimDiameter");
    s.run.input(dn::Input::pickedCurve(circle, P(0, 12.5)));
    s.run.typed("-20,10,0");
    CHECK(s.all<ON_DimRadial>().size() == 2 && std::abs(s.all<ON_DimRadial>()[1]->Measurement() - 25) < 1e-9);
    // A straight line: refused, still asking.
    const auto line = s.doc.add(ON_LineCurve(P(30, 0), P(50, 0)));
    s.run.typed("DimRadius");
    s.run.input(dn::Input::pickedCurve(line, P(40, 0)));
    CHECK(s.run.active() && s.said.find("straight") != std::string::npos);
    s.run.input(dn::Input::escape());
    // Angle between a line and a polyline's segment: 45 inside.
    ON_Polyline pl;
    for (const auto& p : {P(0, 0), P(40, 40), P(60, 40)}) pl.Append(p);
    const auto poly = s.doc.add(ON_PolylineCurve(pl));
    const auto base = s.doc.add(ON_LineCurve(P(0, 0), P(40, 0)));
    s.run.typed("DimAngle");
    s.run.input(dn::Input::pickedCurve(base, P(30, 0)));
    s.run.input(dn::Input::pickedCurve(poly, P(20, 20)));
    s.run.typed("15,5,0");
    CHECK(!s.run.active() && s.all<ON_DimAngular>().size() == 1 &&
          std::abs(s.all<ON_DimAngular>()[0]->Measurement() * 180 / ON_PI - 45) < 1e-9);
    // Parallel lines: refused.
    const auto other = s.doc.add(ON_LineCurve(P(0, 10), P(40, 10)));
    s.run.typed("DimAngle");
    s.run.input(dn::Input::pickedCurve(base, P(30, 0)));
    s.run.input(dn::Input::pickedCurve(other, P(30, 10)));
    CHECK(s.run.active() && s.said.find("parallel") != std::string::npos);
    s.run.input(dn::Input::escape());
    // From points: 90.
    s.run.start("DimAngle", "from points");
    for (const char* t : {"0,0,0", "10,0,0", "0,10,0", "5,5,0"}) s.run.typed(t);
    CHECK(s.all<ON_DimAngular>().size() == 2 && std::abs(s.all<ON_DimAngular>()[1]->Measurement() * 180 / ON_PI - 90) < 1e-9);
    // An arc of 60.
    const auto arc = s.doc.add(ON_ArcCurve(ON_Arc(ON_Circle(P(100, 0), 10), ON_Interval(0, ON_PI / 3))));
    s.run.typed("DimAngle");
    s.run.input(dn::Input::pickedCurve(arc, P(110, 0)));
    s.run.typed("112,5,0");
    CHECK(s.all<ON_DimAngular>().size() == 3 && std::abs(s.all<ON_DimAngular>()[2]->Measurement() * 180 / ON_PI - 60) < 1e-9);
    // One undo takes the last away.
    s.run.typed("Undo");
    CHECK(s.all<ON_DimAngular>().size() == 2);
}

TEST(dim_radial_angle_front_and_file)
{
    Session s;
    // A circle standing in the Front plane: its radius dimension lies in it.
    const auto c = s.doc.add(ON_ArcCurve(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector(0, -1, 0)), 8)));
    s.run.typed("DimRadius");
    s.run.input(dn::Input::pickedCurve(c, P(8, 0, 0)));
    s.run.typed("12,0,6");
    const auto r = s.all<ON_DimRadial>();
    CHECK(r.size() == 1 && std::abs(std::abs(r[0]->Plane().zaxis.y) - 1) < 1e-9 && std::abs(r[0]->Measurement() - 8) < 1e-9);
    s.run.typed("DimDiameter");
    s.run.input(dn::Input::pickedCurve(c, P(0, 0, 8)));
    s.run.typed("-12,0,6");
    s.run.start("DimAngle", "from points");
    for (const char* t : {"30,0,0", "40,0,0", "30,10,0", "35,4,0"}) s.run.typed(t);
    const char* keep = std::getenv("DNURBS_DIM2_3DM");
    const std::string file = keep ? keep : (std::filesystem::temp_directory_path() / "dnurbs_test_dims2.3dm").string();
    CHECK(dn::write3dm(s.doc, file));
    dn::Document back;
    CHECK(dn::read3dm(back, file));
    std::vector<double> m;
    for (const auto& o : back.objects())
        if (const auto* d = ON_Dimension::Cast(o.geometry.get())) m.push_back(d->Measurement());
    CHECK(m.size() == 3 && std::abs(m[0] - 8) < 1e-9 && std::abs(m[1] - 16) < 1e-9 && std::abs(m[2] - ON_PI / 2) < 1e-9);
    if (!keep) std::filesystem::remove(file);
}
