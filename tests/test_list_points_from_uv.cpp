// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// List, PointsFromUV (docs/commands/list_points_from_uv.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said, window;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
        run.setTextWindow([this](const std::string&, const std::string& t) { window = t; });
    }
    std::string list(std::vector<dn::ObjectId> ids)
    {
        said.clear();
        window.clear();
        doc.setSelection(ids);
        run.typed("List");
        return window;
    }
    size_t points() const
    {
        size_t n = 0;
        for (const auto& o : doc.objects())
            if (ON_Point::Cast(o.geometry.get())) ++n;
        return n;
    }
    const ON_Point* point(dn::ObjectId id) const { return ON_Point::Cast(doc.find(id)->geometry.get()); }
};
std::unique_ptr<ON_Brep> box()
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, 10), P(10, 0, 10), P(10, 10, 10), P(0, 10, 10)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
}  // namespace

TEST(list_1_4)
{
    Session s;
    // 1: a degree 3 curve: its degree, its points, its knots.
    ON_NurbsCurve c(3, false, 4, 5);
    const double knots[] = {0, 0, 0, 1, 2, 2, 2};
    for (int i = 0; i < 7; ++i) c.SetKnot(i, knots[i]);
    for (int i = 0; i < 5; ++i) c.SetCV(i, P(i, i % 2 ? 3 : 0, 0));
    const auto curve = s.doc.add(c);
    std::string w = s.list({curve});
    CHECK(has(w, "Object ") && has(w, "layer \"") && has(w, "order = 4 cv_count = 5") && has(w, "CV[ 4] (4, 0, 0)") && has(w, "Knot Vector"));
    CHECK(has(s.said, "1 object listed."));
    // 2: a box: faces, edges, trims.
    const auto b = s.doc.add(*box());
    w = s.list({b});
    CHECK(has(w, "faces") && has(w, "edges") && has(w, "trim"));
    // 3: a broken object: listed too.
    ON_Brep bad(*box());
    bad.m_C3[bad.m_E[0].m_c3i]->Translate(ON_3dVector(0, 0, 1));
    const auto broken = s.doc.add(bad, -1, nullptr, true);
    w = s.list({broken});
    CHECK(has(s.said, "1 object listed.") && has(w, "faces"));
    // 4: two objects.
    w = s.list({curve, b});
    CHECK(has(s.said, "2 objects listed.") && has(w, "Object " + std::to_string(curve)) && has(w, "Object " + std::to_string(b)));
}

TEST(points_from_uv_5_9)
{
    Session s;
    // 5: a 10 x 20 plane, 0.5,0.5: its middle.
    auto* ps = new ON_PlaneSurface(ON_xy_plane);
    ps->SetExtents(0, ON_Interval(0, 10), true);
    ps->SetExtents(1, ON_Interval(0, 20), true);
    std::unique_ptr<ON_Brep> pb(ON_Brep::New());
    ON_Surface* sp = ps;
    pb->Create(sp);
    const auto plane = s.doc.add(*pb);
    const bool couldUndo = s.doc.canUndo();
    s.run.typed("PointsFromUV");
    s.run.input(dn::Input::pickedFace(plane, 0, P(1, 1)));
    s.run.typed("0.5,0.5");
    CHECK(has(s.said, "Point at 5.000, 10.000, 0.000.") && s.points() == 1);
    // 7: out of range: said, no point.
    s.run.typed("1.5,0.5");
    CHECK(has(s.said, "U must be from 0 to 1.") && s.points() == 1);
    // 9: two more ("0.25 0.75" with a space), Enter, one undo takes all three.
    s.run.typed("0.25 0.75");
    s.run.typed("1,1");
    CHECK(s.points() == 3 && s.doc.selected().size() == 3);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && has(s.said, "3 points added."));
    s.doc.undo();
    CHECK(s.points() == 0 && s.doc.canUndo() == couldUndo);

    // 6: Normalized=No on a ball: the surface's own parameters.
    const auto ballId = s.doc.add(*std::unique_ptr<ON_Brep>(ON_BrepSphere(ON_Sphere(P(30, 0, 0), 5))));
    const ON_Brep* ball = ON_Brep::Cast(s.doc.find(ballId)->geometry.get());
    const ON_Surface* bs = ball->m_F[0].SurfaceOf();
    const double u = bs->Domain(0).ParameterAt(0.3), v = bs->Domain(1).ParameterAt(0.6);
    s.said.clear();
    s.run.typed("PointsFromUV");
    s.run.input(dn::Input::pickedFace(ballId, 0, P(35, 0, 0)));
    s.run.typed("Normalized");
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.10g,%.10g", u, v);
    s.run.typed(buf);
    const ON_3dPoint expect = bs->PointAt(u, v);
    CHECK(s.points() == 1);
    for (auto id : s.doc.selected()) CHECK(s.point(id) && s.point(id)->point.DistanceTo(expect) < 1e-9);
    s.run.input(dn::Input::enter());
    // Back to 0 to 1 for the next.
    s.run.typed("PointsFromUV");
    s.run.input(dn::Input::pickedFace(ballId, 0, P(35, 0, 0)));
    s.run.typed("Normalized");
    s.run.input(dn::Input::escape());

    // 8: in a trimmed-away part: put there, and said so.
    std::unique_ptr<ON_Brep> disc(ON_BrepTrimmedPlane(ON_xy_plane, ON_ArcCurve(ON_Circle(P(0, 0), 5))));
    const auto d = s.doc.add(*disc);
    s.said.clear();
    s.run.typed("PointsFromUV");
    s.run.input(dn::Input::pickedFace(d, 0, P(0, 0)));
    s.run.typed("0,0");  // a corner of the square the circle was cut from
    CHECK(has(s.said, "trimmed-away part") && s.points() == 2);
    s.said.clear();
    s.run.typed("0.5,0.5");
    CHECK(!has(s.said, "trimmed-away"));
    s.run.input(dn::Input::enter());
}
