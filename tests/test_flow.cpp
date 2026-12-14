// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include <cstdio>
// Flow (docs/commands/flow.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Deform.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId base = 0, arc = 0;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        base = doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
        // Half a circle of radius 10 about the origin, from (10, 0) round to (-10, 0).
        arc = doc.add(ON_ArcCurve(ON_Arc(ON_Circle(ON_xy_plane, 10.0), ON_Interval(0, ON_PI))));
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    // Flow the selection from the base line (from the end nearest `baseAt`) onto `target` (from the end nearest `targetAt`).
    void flow(std::initializer_list<const char*> options, const ON_3dPoint& baseAt, dn::ObjectId target, const ON_3dPoint& targetAt)
    {
        type({"Flow"});
        for (const char* o : options) type({o});
        run.input(dn::Input::pickedCurve(base, baseAt));
        run.input(dn::Input::pickedCurve(target, targetAt));
    }
};
ON_3dPoint polar(double r, double a, double z = 0) { return P(r * std::cos(a), r * std::sin(a), z); }
const ON_3dPoint& pointOf(const ON_Geometry& g) { return ON_Point::Cast(&g)->point; }
}  // namespace

TEST(flow_1_2_a_rod_and_an_offset_point_onto_an_arc)
{
    Session s;
    const auto rod = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
    const auto pt = s.doc.add(ON_Point(P(5, 3)));
    s.doc.setSelection({rod, pt});
    s.flow({}, P(0, 0), s.arc, P(10, 0));
    CHECK(!s.run.active());
    const auto* c = ON_Curve::Cast(&s.geo(rod));
    bool round = true;
    for (int i = 0; i <= 50; ++i) round = round && std::abs(ON_3dVector(c->PointAt(c->Domain().ParameterAt(i / 50.0))).Length() - 10) < 1e-3;
    CHECK(round && c->PointAtEnd().DistanceTo(polar(10, 2)) < 1e-3);
    // 3 to the left of the base, 5 along it: 3 inside the arc, half a radian round.
    CHECK(pointOf(s.geo(pt)).DistanceTo(polar(7, 0.5)) < 1e-3);
}

TEST(flow_3_stretch)
{
    Session s;
    const auto rod = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
    s.doc.setSelection({rod});
    s.flow({"Stretch"}, P(0, 0), s.arc, P(10, 0));
    CHECK(ON_Curve::Cast(&s.geo(rod))->PointAtEnd().DistanceTo(P(-10, 0)) < 1e-3);
}

TEST(flow_4_from_the_other_end)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(5, 0)));
    const auto b = s.doc.add(ON_Point(P(5, 3)));
    s.doc.setSelection({a, b});
    s.flow({}, P(19, 0), s.arc, P(10, 0));
    // From (20, 0) the point at x = 5 is 15 along; the left side is now -y: 3 to the right, outside the arc.
    CHECK(pointOf(s.geo(a)).DistanceTo(polar(10, 1.5)) < 1e-3 && pointOf(s.geo(b)).DistanceTo(polar(13, 1.5)) < 1e-3);
}

TEST(flow_5_rigid)
{
    Session s;
    std::vector<dn::ObjectId> boxes;
    for (int i = 0; i < 3; ++i) {
        const std::string a = std::to_string(i * 6) + ",-0.5", b = std::to_string(i * 6 + 1) + ",0.5";
        s.type({"Box", a.c_str(), b.c_str(), "1"});
        boxes.push_back(s.last());
    }
    s.doc.setSelection(boxes);
    s.flow({"Rigid"}, P(0, 0), s.arc, P(10, 0));
    for (size_t i = 0; i < boxes.size(); ++i) {
        const auto* b = ON_Brep::Cast(&s.geo(boxes[i]));
        CHECK(b && b->IsValid() && std::abs(dn::brepVolume(*b).value - 1) < 1e-9);
        // Still a unit box: its vertices are 1 apart along its edges.
        CHECK(std::abs(b->m_E[0].PointAtStart().DistanceTo(b->m_E[0].PointAtEnd()) - 1) < 1e-9);
        const ON_3dPoint c = b->BoundingBox().Center();
        CHECK(std::abs(std::hypot(c.x, c.y) - 10) < 1e-3 && std::abs(c.z - 0.5) < 1e-9);
    }
}

TEST(flow_6_line)
{
    Session s;
    const auto pt = s.doc.add(ON_Point(P(5, 3)));
    s.doc.setSelection({pt});
    s.type({"Flow", "Line", "0,0,0", "20,0,0"});
    s.run.input(dn::Input::pickedCurve(s.arc, P(10, 0)));
    CHECK(!s.run.active() && pointOf(s.geo(pt)).DistanceTo(polar(7, 0.5)) < 1e-3);
}

TEST(flow_7_past_the_ends)
{
    Session s;
    const auto pt = s.doc.add(ON_Point(P(-5, 0)));
    s.doc.setSelection({pt});
    s.flow({}, P(0, 0), s.arc, P(10, 0));
    CHECK(pointOf(s.geo(pt)).DistanceTo(P(10, -5)) < 1e-3);
}

TEST(flow_8_closed_target)
{
    Session s;
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(ON_xy_plane, 3.0)));
    const auto rod = s.doc.add(ON_LineCurve(P(0, 0), P(20, 0)));
    s.doc.setSelection({rod});
    s.flow({}, P(0, 0), circle, P(3, 0));
    const double round = 20 - 6 * ON_PI;
    CHECK(ON_Curve::Cast(&s.geo(rod))->PointAtEnd().DistanceTo(polar(3, round / 3)) < 1e-2);
}

TEST(flow_9_space_curve_without_flips)
{
    Session s;
    ON_NurbsCurve helix(3, false, 4, 40);
    helix.MakeClampedUniformKnotVector(1.0);
    for (int i = 0; i < 40; ++i) helix.SetCV(i, P(5 * std::cos(i * 0.5), 5 * std::sin(i * 0.5), i * 0.6));
    const auto h = s.doc.add(helix);
    std::vector<dn::ObjectId> pts;
    for (int i = 0; i <= 60; ++i) pts.push_back(s.doc.add(ON_Point(P(i * 0.5, 1))));
    s.doc.setSelection(pts);
    s.flow({}, P(0, 0), h, helix.PointAtStart());
    double most = 0, sum = 0;
    for (size_t i = 1; i < pts.size(); ++i) {
        const double d = pointOf(s.geo(pts[i])).DistanceTo(pointOf(s.geo(pts[i - 1])));
        most = std::max(most, d);
        sum += d;
    }
    // Evenly spread, no sudden jump where a frame flips.
    CHECK(most < 2 * sum / double(pts.size() - 1));
}

TEST(flow_10_solids_stay_solid)
{
    Session s;
    s.type({"Box", "0,-1", "20,1", "2"});
    const auto box = s.last();
    s.type({"Cylinder", "10,0,4", "1", "2"});
    const auto cyl = s.last();
    s.doc.setSelection({box, cyl});
    s.flow({}, P(0, 0), s.arc, P(10, 0));
    for (auto id : {box, cyl}) {
        const auto* b = ON_Brep::Cast(&s.geo(id));
        CHECK(b && b->IsValid() && b->IsSolid());
        int cvs = 0;
        for (int f = 0; b && f < b->m_F.Count(); ++f) {
            ON_NurbsSurface n;
            b->m_F[f].GetNurbForm(n);
            cvs += n.CVCount(0) * n.CVCount(1);
        }
        CHECK(cvs < 3000);
    }
}

TEST(flow_11_12_copy_and_escape)
{
    Session s;
    const auto pt = s.doc.add(ON_Point(P(5, 3)));
    s.doc.setSelection({pt});
    s.flow({"Copy"}, P(0, 0), s.arc, P(10, 0));
    CHECK(pointOf(s.geo(pt)).DistanceTo(P(5, 3)) < 1e-12 && s.doc.selected().size() == 1 && pointOf(s.geo(s.doc.selected()[0])).DistanceTo(polar(7, 0.5)) < 1e-3);
    s.type({"Undo"});
    s.doc.setSelection({pt});
    s.type({"Flow"});
    s.run.input(dn::Input::pickedCurve(s.base, P(0, 0)));
    CHECK(!s.run.preview(P(1, 1)).empty());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active() && pointOf(s.geo(pt)).DistanceTo(P(5, 3)) < 1e-12);
}

TEST(flow_13_structure_lines_thin_out_gradually)
{
    // Boxes flowed along a curve whose bending changes a lot (the user's Untitled22): more points where it bends most,
    // spread so that no span is over twice as long as the one next to it, so the structure lines do not crowd into one
    // side of a box with a long empty stretch beside them.
    Session s;
    ON_NurbsCurve curve(3, false, 4, 7);
    const double knots[9] = {0, 0, 0, 1, 2, 3, 4, 4, 4};
    for (int i = 0; i < 9; ++i) curve.SetKnot(i, knots[i]);
    const ON_3dPoint cvs[7] = {P(-25.1797, 13.4642), P(-24.0104, -11.0150), P(-5.0618, 4.6589), P(17.8770, 11.4688),
                               P(26.4447, 4.7689), P(12.5911, -9.4557), P(26.1855, -25.9635)};
    for (int i = 0; i < 7; ++i) curve.SetCV(i, cvs[i]);
    const auto target = s.doc.add(curve);
    const auto base = s.doc.add(ON_LineCurve(P(-14.4, 53.9), P(109.7, 53.9)));
    std::vector<dn::ObjectId> boxes;
    for (int i = 0; i < 20; ++i) {
        const std::string a = std::to_string(-12 + i * 6) + ",52", b = std::to_string(-8 + i * 6) + ",56";
        s.type({"Box", a.c_str(), b.c_str(), "3"});
        boxes.push_back(s.last());
    }
    s.doc.setSelection(boxes);
    s.type({"Flow"});
    s.run.input(dn::Input::pickedCurve(base, P(-14.4, 53.9)));
    s.run.input(dn::Input::pickedCurve(target, curve.PointAtStart()));
    double worst = 1;
    bool solid = true;
    for (auto id : boxes) {
        const auto* b = ON_Brep::Cast(&s.geo(id));
        solid = solid && b && b->IsValid() && b->IsSolid();
        for (int f = 0; b && f < b->m_F.Count(); ++f) {
            ON_NurbsSurface n;
            b->m_F[f].GetNurbForm(n);
            for (int dir = 0; dir < 2; ++dir) {
                std::vector<double> k(size_t(n.SpanCount(dir) + 1));
                n.GetSpanVector(dir, k.data());
                for (size_t i = 1; i + 1 < k.size(); ++i) {
                    const double a = k[i] - k[i - 1], c = k[i + 1] - k[i];
                    worst = std::max(worst, std::max(a, c) / std::min(a, c));
                }
            }
        }
    }
    CHECK(solid && worst <= 2.0001);
}

TEST(flow_14_the_flow_is_smooth)
{
    // Boxes along the user's curve (Untitled23): each box needs the same few points. Frames blended straight between
    // stations made the flow kink a little at every station; where that passed the tolerance the points piled up.
    Session s;
    ON_NurbsCurve curve(3, false, 4, 7);
    const double knots[9] = {0, 0, 0, 1, 2, 3, 4, 4, 4};
    for (int i = 0; i < 9; ++i) curve.SetKnot(i, knots[i]);
    const ON_3dPoint cvs[7] = {P(-25.1797, 13.4642), P(-22.2574, -47.7151), P(25.0996, -8.5425), P(82.4292, 8.4771),
                               P(103.8419, -8.2675), P(69.2187, -43.8182), P(103.1943, -85.0751)};
    for (int i = 0; i < 7; ++i) curve.SetCV(i, cvs[i]);
    const auto target = s.doc.add(curve);
    const auto base = s.doc.add(ON_LineCurve(P(-14.3553, 53.9052), P(109.6864, 53.9052)));
    std::vector<dn::ObjectId> boxes;
    for (int i = 0; i < 30; ++i) {
        const std::string a = std::to_string(-12 + i * 4) + ",52", b = std::to_string(-12 + i * 4 + 2.4) + ",56";
        s.type({"Box", a.c_str(), b.c_str(), "3"});
        boxes.push_back(s.last());
    }
    s.doc.setSelection(boxes);
    s.type({"Flow"});
    s.run.input(dn::Input::pickedCurve(base, P(-14.3553, 53.9052)));
    s.run.input(dn::Input::pickedCurve(target, curve.PointAtStart()));
    int most = 0;
    for (auto id : boxes) {
        const auto* b = ON_Brep::Cast(&s.geo(id));
        int cv = 0;
        for (int f = 0; b && f < b->m_F.Count(); ++f) {
            ON_NurbsSurface n;
            b->m_F[f].GetNurbForm(n);
            cv += n.CVCount(0) * n.CVCount(1);
        }
        most = std::max(most, cv);
    }
    CHECK(most < 150);  // 292 when the flow kinked at its stations
}
