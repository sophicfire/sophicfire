// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// FlowAlongSrf (docs/commands/flow_along_srf.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/Deform.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
// Half a cylinder of radius 5 about the line x = 30, y = 0, from z = 0 to 10: the arc runs from (35, 0) over (30, 5) to (25, 0).
std::unique_ptr<ON_Brep> halfCylinder()
{
    ON_ArcCurve arc(ON_Arc(ON_Circle(ON_Plane(P(30, 0), ON_3dVector(1, 0, 0), ON_3dVector(0, 1, 0)), 5.0), ON_Interval(0, ON_PI)));
    ON_NurbsCurve c;
    arc.GetNurbForm(c);
    auto* s = new ON_NurbsSurface(3, true, c.Order(), 2, c.CVCount(), 2);
    for (int i = 0; i < c.KnotCount(); ++i) s->SetKnot(0, i, c.Knot(i));
    s->SetKnot(1, 0, 0);
    s->SetKnot(1, 1, 1);
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint h;
        c.GetCV(i, h);
        for (int j = 0; j < 2; ++j) s->SetCV(i, j, ON_4dPoint(h.x, h.y, 10.0 * j * h.w, h.w));
    }
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* made = s;
    b->Create(made);
    return b;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    dn::ObjectId plane = 0, target = 0;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        type({"Plane", "0,0", "10,10"});
        plane = doc.objects().back().id;
        target = doc.add(*halfCylinder());
        doc.clearSelection();
    }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    dn::ObjectId last() const { return doc.objects().back().id; }
    const ON_Geometry& geo(dn::ObjectId id) const { return *doc.find(id)->geometry; }
    const ON_Surface& targetSurface() const { return *ON_Brep::Cast(&geo(target))->m_F[0].SurfaceOf(); }
    void flow(std::initializer_list<const char*> options, const ON_3dPoint& baseCorner, const ON_3dPoint& targetCorner)
    {
        type({"FlowAlongSrf"});
        for (const char* o : options) type({o});
        run.input(dn::Input::pickedFace(plane, 0, baseCorner));
        run.input(dn::Input::pickedFace(target, 0, targetCorner));
    }
    double offTarget(const ON_3dPoint& p) const
    {
        double u = 0, v = 0;
        return dn::nearestOnSurface(targetSurface(), p, u, v);
    }
};
const ON_3dPoint& pointOf(const ON_Geometry& g) { return ON_Point::Cast(&g)->point; }
}  // namespace

TEST(flowsrf_1_2_points_land_and_keep_their_height)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(5, 5, 0)));
    const auto b = s.doc.add(ON_Point(P(5, 5, 1)));
    s.doc.setSelection({a, b});
    s.flow({}, P(0, 0), P(35, 0, 0));
    CHECK(!s.run.active());
    CHECK(pointOf(s.geo(a)).DistanceTo(P(30, 5, 5)) < 1e-6);  // the middle goes to the middle
    CHECK(pointOf(s.geo(b)).DistanceTo(P(30, 6, 5)) < 1e-6);  // 1 above, on the outside
}

TEST(flowsrf_3_a_box_wraps_round)
{
    Session s;
    s.type({"Box", "2,2", "4,4", "1"});
    const auto box = s.last();
    s.doc.setSelection({box});
    s.flow({}, P(0, 0), P(35, 0, 0));
    const auto* b = ON_Brep::Cast(&s.geo(box));
    CHECK(b && b->IsValid() && b->IsSolid());
    CHECK(b && dn::meshVolume(*b) > 0);  // faces out (the pairing of the corners mirrors here)
    // Its bottom lies on the cylinder, its top 1 outside it.
    bool on = true;
    for (int i = 0; b && i < b->m_V.Count(); ++i) {
        const ON_3dPoint p = b->m_V[i].point;
        const double r = std::hypot(p.x - 30, p.y);
        on = on && (std::abs(r - 5) < 1e-6 || std::abs(r - 6) < 1e-6);
    }
    CHECK(on);
    int cvs = 0;
    for (int f = 0; b && f < b->m_F.Count(); ++f) {
        ON_NurbsSurface n;
        b->m_F[f].GetNurbForm(n);
        cvs += n.CVCount(0) * n.CVCount(1);
    }
    CHECK(cvs < 600);
}

TEST(flowsrf_4_corners_turn_the_result)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(2, 1)));
    s.doc.setSelection({a});
    s.flow({"Copy"}, P(0, 0), P(35, 0, 0));
    const ON_3dPoint first = pointOf(s.geo(s.doc.selected()[0]));
    s.doc.setSelection({a});
    s.flow({"Copy"}, P(10, 0), P(35, 0, 0));
    const ON_3dPoint second = pointOf(s.geo(s.doc.selected()[0]));
    CHECK(first.DistanceTo(second) > 1 && s.offTarget(first) < 1e-6 && s.offTarget(second) < 1e-6);
}

TEST(flowsrf_6_rigid)
{
    Session s;
    s.type({"Box", "4.5,4.5", "5.5,5.5", "1"});
    const auto box = s.last();
    s.doc.setSelection({box});
    s.flow({"Rigid"}, P(0, 0), P(35, 0, 0));
    const auto* b = ON_Brep::Cast(&s.geo(box));
    CHECK(b && b->IsValid() && std::abs(dn::brepVolume(*b).value - 1) < 1e-9 && dn::meshVolume(*b) > 0);
    // Stood up on the cylinder where its middle went: its centre 0.5 outside the surface, at the top of the arc.
    CHECK(b && b->BoundingBox().Center().DistanceTo(P(30, 5.5, 5)) < 1e-3);
}

TEST(flowsrf_7_constrain)
{
    Session s;
    const auto line = s.doc.add(ON_LineCurve(P(1, 5, 2), P(9, 5, 2)));
    s.doc.setSelection({line});
    s.flow({"Constrain"}, P(0, 0), P(35, 0, 0));
    const auto* c = ON_Curve::Cast(&s.geo(line));
    double far = 0;
    for (int i = 0; i <= 40; ++i) far = std::max(far, s.offTarget(c->PointAt(c->Domain().ParameterAt(i / 40.0))));
    CHECK(far < 0.001);
}

TEST(flowsrf_8_past_the_edges)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(-2, 5, 0)));
    s.doc.setSelection({a});
    s.flow({}, P(0, 0), P(35, 0, 0));
    const ON_3dPoint p = pointOf(s.geo(a));
    CHECK(std::isfinite(p.x) && s.offTarget(p) > 1);
}

TEST(flowsrf_9_polysurface_target)
{
    Session s;
    s.type({"Box", "50,0", "60,10", "10"});
    const auto box = s.last();
    const auto a = s.doc.add(ON_Point(P(5, 5, 0)));
    s.doc.setSelection({a});
    s.type({"FlowAlongSrf"});
    s.run.input(dn::Input::pickedFace(s.plane, 0, P(0, 0)));
    s.run.input(dn::Input::pickedFace(box, 0, P(50, 0, 0)));
    CHECK(s.run.active() && s.said.find("single surface") != std::string::npos);
    s.run.input(dn::Input::escape());
    CHECK(pointOf(s.geo(a)).DistanceTo(P(5, 5, 0)) < 1e-12);
}

TEST(flowsrf_11_12_copy_undo_escape)
{
    Session s;
    const auto a = s.doc.add(ON_Point(P(5, 5, 0)));
    s.doc.setSelection({a});
    s.flow({"Copy"}, P(0, 0), P(35, 0, 0));
    CHECK(pointOf(s.geo(a)).DistanceTo(P(5, 5, 0)) < 1e-12 && s.doc.selected().size() == 1);
    s.type({"Undo"});
    s.doc.setSelection({a});
    s.type({"FlowAlongSrf"});
    s.run.input(dn::Input::pickedFace(s.plane, 0, P(0, 0)));
    CHECK(!s.run.preview(P(1, 1)).empty());
    s.run.input(dn::Input::escape());
    CHECK(!s.run.active());
}
