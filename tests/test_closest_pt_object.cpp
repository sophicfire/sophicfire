// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ClosestPt's Object mode (docs/commands/closest_pt_object.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/ClosestBetween.h"
#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/commands/PointsFromObjectsCommands.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::ClosestPtCommand::rememberedCreatePoint() = true;
        dn::ClosestPtCommand::rememberedCreateLine() = false;
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session()
    {
        dn::ClosestPtCommand::rememberedCreatePoint() = true;
        dn::ClosestPtCommand::rememberedCreateLine() = false;
    }
    // ClosestPt's toolbar left click: measure `objects` to `reference`.
    void measure(const std::vector<dn::ObjectId>& objects, dn::ObjectId reference)
    {
        doc.setSelection(objects);
        run.start("ClosestPt", "Object");
        doc.setSelection({reference});
        run.input(dn::Input::enter());
    }
};

std::vector<ON_3dPoint> pointObjects(const dn::Document& doc)
{
    std::vector<ON_3dPoint> out;
    for (const auto& o : doc.objects())
        if (const auto* p = ON_Point::Cast(o.geometry.get())) out.push_back(p->point);
    return out;
}

int lineCount(const dn::Document& doc)
{
    int n = 0;
    for (const auto& o : doc.objects()) n += ON_LineCurve::Cast(o.geometry.get()) != nullptr;
    return n;
}

std::unique_ptr<ON_Brep> box(ON_3dPoint lo, ON_3dPoint hi)
{
    ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                       P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}

}  // namespace

TEST(closest_pt_object_1_skew_lines)
{
    // Two lines that do not meet, at a narrow angle (slow for projecting back and forth alone).
    const ON_3dPoint p1(0, 0, 0), q1(10, 0, 0), p2(1, -4, 2), q2(9, 3, 3.5);
    const ON_3dVector u = q1 - p1, v = q2 - p2, w = p1 - p2;
    const double a = u * u, b = u * v, c = v * v, d = u * w, e = v * w, den = a * c - b * b;
    const double s = (b * e - c * d) / den, t = (a * e - b * d) / den;  // the formula, both inside the segments
    CHECK(s > 0 && s < 1 && t > 0 && t < 1);
    const ON_3dPoint ea = p1 + s * u, eb = p2 + t * v;

    Session ss;
    const auto la = ss.doc.add(ON_LineCurve(p1, q1));
    const auto lb = ss.doc.add(ON_LineCurve(p2, q2));
    ss.measure({la}, lb);
    const auto pts = pointObjects(ss.doc);
    CHECK(pts.size() == 2);
    if (pts.size() == 2) {
        CHECK(pts[0].DistanceTo(ea) < 1e-9);
        CHECK(pts[1].DistanceTo(eb) < 1e-9);
        CHECK(std::fabs(pts[0].DistanceTo(pts[1]) - ea.DistanceTo(eb)) < 1e-9);
    }
    CHECK(has(ss.said, "Closest distance"));
    CHECK(has(ss.said, "#" + std::to_string(la) + " and #" + std::to_string(lb)));
    CHECK(!has(ss.said, "stretch"));
    CHECK(ss.doc.selected().size() == 2);
}

TEST(closest_pt_object_2_circle_and_line)
{
    const ON_Circle circle(ON_Plane::World_xy, P(1, 2), 3);
    const ON_ArcCurve arc(circle);
    const ON_LineCurve line(P(-20, 12), P(25, 12));  // 10 from the centre
    dn::ClosestPair pair;
    CHECK(dn::closestBetween(arc, line, 0.001, pair));
    CHECK(std::fabs(pair.distance - (10 - 3)) < 1e-9);
    CHECK(pair.a.DistanceTo(P(1, 5)) < 1e-9);
    CHECK(pair.b.DistanceTo(P(1, 12)) < 1e-9);
    CHECK(!pair.touching && !pair.stretch);
    // The other way round, and as a NURBS circle.
    ON_NurbsCurve nc;
    circle.GetNurbForm(nc);
    CHECK(dn::closestBetween(line, nc, 0.001, pair));
    CHECK(std::fabs(pair.distance - 7) < 1e-9);
    CHECK(pair.b.DistanceTo(P(1, 5)) < 1e-9);
}

TEST(closest_pt_object_3_sphere_and_curve)
{
    const ON_Sphere sphere(P(0, 0, 0), 5);
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(sphere));
    ON_NurbsCurve crv(3, false, 4, 5);
    ON_MakeClampedUniformKnotVector(4, 5, crv.m_knot, 1.0);
    const ON_3dPoint cv[5] = {P(-12, 9, -3), P(-4, 7, 6), P(2, 10, 1), P(8, 6, 4), P(13, 11, -2)};
    for (int i = 0; i < 5; ++i) crv.SetCV(i, cv[i]);

    Session ss;
    const auto is = ss.doc.add(*ball);
    const auto ic = ss.doc.add(crv);
    ss.measure({ic}, is);
    const auto pts = pointObjects(ss.doc);
    CHECK(pts.size() == 2);
    if (pts.size() != 2) return;
    const ON_3dPoint onCurve = pts[0], onBall = pts[1];
    // On the sphere, along the radius toward the curve's point.
    CHECK(std::fabs(onBall.DistanceTo(sphere.Center()) - 5) < 1e-9);
    ON_3dVector dir = onCurve - sphere.Center();
    dir.Unitize();
    CHECK(onBall.DistanceTo(sphere.Center() + 5 * dir) < 1e-8);
    // On the curve, and its point nearest the centre (the curve's tangent across the radius).
    const double t = dn::closestParameter(crv, onCurve);
    CHECK(crv.PointAt(t).DistanceTo(onCurve) < 1e-9);
    // The distance against a fine walk along the curve.
    double best = 1e300;
    for (int i = 0; i <= 200000; ++i) best = std::min(best, crv.PointAt(i / 200000.0).DistanceTo(sphere.Center()) - 5);
    CHECK(std::fabs(onCurve.DistanceTo(onBall) - best) < 1e-8);
}

TEST(closest_pt_object_4_two_boxes)
{
    std::unique_ptr<ON_Brep> b1 = box(P(0, 0, 0), P(10, 10, 10));
    std::unique_ptr<ON_Brep> b2 = box(P(13.25, 2, 1), P(20, 8, 5));
    Session ss;
    const auto i1 = ss.doc.add(*b1);
    const auto i2 = ss.doc.add(*b2);
    dn::ClosestPtCommand::rememberedCreateLine() = true;
    ss.measure({i1}, i2);
    const auto pts = pointObjects(ss.doc);
    CHECK(pts.size() == 2 && lineCount(ss.doc) == 1);
    if (pts.size() == 2) {
        CHECK(std::fabs(pts[0].x - 10) < 1e-9 && std::fabs(pts[1].x - 13.25) < 1e-9);
        CHECK(std::fabs(pts[0].DistanceTo(pts[1]) - 3.25) < 1e-9);
    }
    CHECK(has(ss.said, "3.250"));
    CHECK(has(ss.said, "same along a stretch"));  // the faces facing each other are parallel
    // Boxes apart diagonally: the gap between the nearest corners.
    std::unique_ptr<ON_Brep> b3 = box(P(13, 14, 22), P(15, 16, 23));
    dn::ClosestPair pair;
    CHECK(dn::closestBetween(*b1, *b3, 0.001, pair));
    CHECK(std::fabs(pair.distance - std::sqrt(9.0 + 16 + 144)) < 1e-9);
}

TEST(closest_pt_object_5_crossing_curves)
{
    Session ss;
    const auto ia = ss.doc.add(ON_ArcCurve(ON_Circle(ON_Plane::World_xy, P(0, 0), 5)));
    const auto ib = ss.doc.add(ON_LineCurve(P(3, -10), P(3, 10)));
    ss.measure({ia}, ib);
    const auto pts = pointObjects(ss.doc);
    CHECK(pts.size() == 1);  // one point, at one of the crossings
    if (pts.size() == 1) CHECK(pts[0].DistanceTo(P(3, 4)) < 1e-6 || pts[0].DistanceTo(P(3, -4)) < 1e-6);
    CHECK(has(ss.said, "they touch / intersect"));
    CHECK(has(ss.said, "Closest distance 0.000"));
    // A curve through a polysurface touches it too.
    std::unique_ptr<ON_Brep> b = box(P(0, 0, 0), P(10, 10, 10));
    dn::ClosestPair pair;
    CHECK(dn::closestBetween(ON_LineCurve(P(-5, 5, 5), P(20, 5, 7)), *b, 0.001, pair));
    CHECK(pair.touching && pair.distance == 0);
}

TEST(closest_pt_object_6_parallel_lines)
{
    Session ss;
    const auto ia = ss.doc.add(ON_LineCurve(P(0, 0, 0), P(10, 0, 0)));
    const auto ib = ss.doc.add(ON_LineCurve(P(2, 3, 4), P(8, 3, 4)));
    ss.measure({ia}, ib);
    const auto pts = pointObjects(ss.doc);
    CHECK(pts.size() == 2);
    if (pts.size() == 2) CHECK(std::fabs(pts[0].DistanceTo(pts[1]) - 5) < 1e-9);
    CHECK(has(ss.said, "same along a stretch"));
}

TEST(closest_pt_object_6b_mesh_point_cloud)
{
    ON_Mesh m(2, 4, false, false);
    m.SetVertex(0, P(0, 0));
    m.SetVertex(1, P(10, 0));
    m.SetVertex(2, P(10, 10));
    m.SetVertex(3, P(0, 10));
    m.SetTriangle(0, 0, 1, 2);
    m.SetTriangle(1, 0, 2, 3);
    ON_PointCloud pc;
    pc.AppendPoint(P(4, 6, 9));
    pc.AppendPoint(P(14, 3, 1));
    dn::ClosestPair pair;
    CHECK(dn::closestBetween(pc, m, 0.001, pair));
    CHECK(std::fabs(pair.distance - std::sqrt(16.0 + 1)) < 1e-9);
    CHECK(pair.b.DistanceTo(P(10, 3)) < 1e-9);
    CHECK(dn::closestBetween(ON_Point(P(5, 5, -2)), m, 0.001, pair) && std::fabs(pair.distance - 2) < 1e-12);
    // Curves against a mesh.
    CHECK(dn::closestBetween(ON_LineCurve(P(12, 2, 3), P(12, 8, 3)), m, 0.001, pair));
    CHECK(std::fabs(pair.distance - std::sqrt(13.0)) < 1e-9 && std::fabs(pair.b.x - 10) < 1e-9 && pair.stretch);
    CHECK(dn::closestBetween(ON_LineCurve(P(2, 3, 5), P(6, 7, -5)), m, 0.001, pair));
    CHECK(pair.touching && pair.a.DistanceTo(P(4, 5)) < 0.001);  // through the mesh
}

TEST(closest_pt_object_7_undo_escape_remembered)
{
    Session ss;
    const auto ia = ss.doc.add(ON_LineCurve(P(0, 0, 0), P(10, 0, 0)));
    const auto ib = ss.doc.add(ON_LineCurve(P(5, 3, -5), P(5, 3, 5)));
    const std::size_t start = ss.doc.objects().size();

    // The plain command still asks for a base point; the Object option switches.
    ss.doc.setSelection({ia});
    ss.run.typed("ClosestPt");
    CHECK(has(ss.run.promptLine(), "Base point"));
    CHECK(has(ss.run.promptLine(), "Object"));
    ss.run.typed("Object");
    CHECK(has(ss.run.promptLine(), "object to measure to"));
    CHECK(ss.doc.selected().empty());
    ss.run.typed("CreateLine");
    CHECK(has(ss.run.promptLine(), "CreateLine=Yes"));
    // Enter with nothing new picked: still asks.
    ss.run.input(dn::Input::enter());
    CHECK(ss.run.active());
    ss.doc.setSelection({ib});
    ss.run.input(dn::Input::enter());
    CHECK(!ss.run.active());
    CHECK(ss.doc.objects().size() == start + 3);  // two points and a line
    CHECK(has(ss.said, "Closest distance 3.000"));
    // One undo takes all of it away.
    ss.run.typed("Undo");
    CHECK(ss.doc.objects().size() == start);
    // CreateLine remembered.
    ss.doc.setSelection({ia});
    ss.run.start("ClosestPt", "Object");
    CHECK(has(ss.run.promptLine(), "CreateLine=Yes"));
    // Esc: nothing made, the option change not kept.
    ss.run.typed("CreateLine");
    ss.run.input(dn::Input::escape());
    CHECK(ss.doc.objects().size() == start);
    CHECK(dn::ClosestPtCommand::rememberedCreateLine());
    // Nothing selected first: asks for the objects, then the other one.
    ss.doc.clearSelection();
    ss.run.start("ClosestPt", "Object");
    CHECK(has(ss.run.promptLine(), "Select objects"));
    ss.doc.setSelection({ia});
    ss.run.input(dn::Input::enter());
    CHECK(has(ss.run.promptLine(), "object to measure to"));
    ss.run.input(dn::Input::escape());
    CHECK(ss.doc.objects().size() == start);
}
