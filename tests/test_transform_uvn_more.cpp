// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveUVN, NudgeUVN, OrientCrvToEdge, FixedLengthCrvEdit, ScaleNU, Splop, Maelstrom
// (docs/commands/transform_uvn_more.md, section 5).
#include <cmath>
#include <string>

#include "core/CommandRunner.h"
#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/TransformMore.h"
#include "core/commands/AxisNudgeCommands.h"
#include "core/commands/TransformMoreCommands.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(const ON_3dPoint& a, const ON_3dPoint& b, double tol = 1e-6) { return a.DistanceTo(b) <= tol; }

struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;
    Session()
    {
        dn::nudgeSteps() = {};
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    ~Session() { dn::nudgeSteps() = {}; }
    void type(std::initializer_list<const char*> in)
    {
        for (const char* t : in) run.typed(t);
    }
    // A flat 3 x 3 surface, degree 2, `size` square, lying in the plane given (origin at its corner).
    dn::ObjectId flatSurface(const ON_Plane& pl, double size = 10)
    {
        auto* ns = new ON_NurbsSurface(3, false, 3, 3, 3, 3);
        ns->MakeClampedUniformKnotVector(0, 1.0);
        ns->MakeClampedUniformKnotVector(1, 1.0);
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) ns->SetCV(i, j, pl.PointAt(i * size / 2, j * size / 2));
        ON_Brep b;
        ON_Surface* s = ns;
        b.Create(s);
        return doc.add(b);
    }
    dn::ObjectId box(const ON_3dPoint& lo, const ON_3dPoint& hi)
    {
        ON_3dPoint c[8] = {P(lo.x, lo.y, lo.z), P(hi.x, lo.y, lo.z), P(hi.x, hi.y, lo.z), P(lo.x, hi.y, lo.z),
                           P(lo.x, lo.y, hi.z), P(hi.x, lo.y, hi.z), P(hi.x, hi.y, hi.z), P(lo.x, hi.y, hi.z)};
        ON_Brep* b = ON_BrepBox(c);
        const auto id = doc.add(*b);
        delete b;
        return id;
    }
    std::vector<ON_3dPoint> cps(dn::ObjectId id) const { return dn::controlPoints(*doc.find(id)->geometry); }
    const ON_Curve* curve(dn::ObjectId id) const { return ON_Curve::Cast(doc.find(id)->geometry.get()); }
    bool saidText(const char* t) const { return said.find(t) != std::string::npos; }
};
double lengthOf(const ON_Curve& c) { return dn::arcLength(c, c.Domain().Min(), c.Domain().Max()); }
}  // namespace

TEST(uvn_1_move_uvn_middle_point_along_normal)
{
    Session s;
    const auto id = s.flatSurface(ON_xy_plane);
    const auto before = s.cps(id);
    CHECK(before.size() == 9);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 4);
    s.type({"MoveUVN"});
    CHECK(s.run.active());
    s.type({"N", "2"});  // N, then the distance: applied at once
    auto after = s.cps(id);
    CHECK(near(after[4], before[4] + ON_3dVector(0, 0, 2)));
    for (int i = 0; i < 9; ++i)
        if (i != 4) CHECK(near(after[size_t(i)], before[size_t(i)]));
    // U and V: along the surface's directions there; "U=1" in one go.
    s.type({"U=1"});
    after = s.cps(id);
    CHECK(near(after[4], before[4] + ON_3dVector(1, 0, 2)));
    // The window's slider let go: "apply u,v,n".
    s.type({"apply 0,-1,0"});
    after = s.cps(id);
    CHECK(near(after[4], before[4] + ON_3dVector(1, -1, 2)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    // Each move its own undo step.
    CHECK(s.doc.undo());
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(1, 0, 2)));
    CHECK(s.doc.undo());
    CHECK(s.doc.undo());
    CHECK(near(s.cps(id)[4], before[4]));
    // With three numbers on the macro line it moves and ends.
    s.run.start("MoveUVN", "0 0 -3");
    CHECK(!s.run.active());
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(0, 0, -3)));
}

TEST(uvn_1b_each_point_by_its_own_surface)
{
    Session s;
    const auto flat = s.flatSurface(ON_xy_plane);
    const auto wall = s.flatSurface(ON_Plane(P(0, 20, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis));  // normal -y
    const auto f0 = s.cps(flat), w0 = s.cps(wall);
    s.doc.setPointsOn(flat, true);
    s.doc.setPointsOn(wall, true);
    s.doc.selectPoint(flat, 4);
    s.doc.selectPoint(wall, 4);
    s.run.start("MoveUVN", "0,0,1");
    CHECK(near(s.cps(flat)[4], f0[4] + ON_3dVector(0, 0, 1)));
    CHECK(near(s.cps(wall)[4], w0[4] + ON_3dVector(0, -1, 0)));
    CHECK(s.saidText("Moved 2 control points"));
    // A curve's points go along its tangent, normal, binormal.
    const auto crv = s.doc.add(ON_LineCurve(P(0, -5, 0), P(10, -5, 0)));
    s.doc.clearPointSelection();
    s.doc.setPointsOn(crv, true);
    s.doc.selectPoint(crv, 1);
    s.run.start("MoveUVN", "1,2,0");  // along the line, then across it in the construction plane
    CHECK(near(s.cps(crv)[1], P(11, -3, 0)));
    // The surfaces' points not moved again.
    CHECK(near(s.cps(flat)[4], f0[4] + ON_3dVector(0, 0, 1)));
    // Nothing selected: it asks for control points.
    s.doc.clearPointSelection();
    s.type({"MoveUVN"});
    CHECK(s.run.active() && s.run.prompt().pickPoints);
    s.run.input(dn::Input::escape());
}

TEST(uvn_2_nudge_uvn_alt_page_up)
{
    Session s;
    const auto id = s.flatSurface(ON_xy_plane);
    const auto before = s.cps(id);
    s.doc.setPointsOn(id, true);
    s.doc.selectPoint(id, 4);
    // Alt+PageUp runs "NudgeUVN N+" (the window's shortcut); the step is Nudge's step, 1.
    s.run.start("NudgeUVN", "N+");
    CHECK(!s.run.active());
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(0, 0, 1)));
    s.run.start("NudgeUVN", "U-");
    s.run.start("NudgeUVN", "V+");
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(-1, 1, 1)));
    CHECK(s.saidText("along V+"));
    dn::nudgeSteps().distance = 0.25;
    s.run.start("NudgeUVN", "N-");
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(-1, 1, 0.75)));
    // Each nudge its own undo step.
    CHECK(s.doc.undo());
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(-1, 1, 1)));
    // From the button: the direction asked for.
    s.type({"NudgeUVN"});
    CHECK(s.run.active());
    s.type({"N+"});
    CHECK(!s.run.active());
    CHECK(near(s.cps(id)[4], before[4] + ON_3dVector(-1, 1, 1.25)));
}

TEST(uvn_3_orient_circle_to_edge_middle)
{
    Session s;
    const auto box = s.box(P(0, 0, -4), P(10, 4, 0));
    const auto* b = ON_Brep::Cast(s.doc.find(box)->geometry.get());
    // The top front edge along x: y = 0, z = 0.
    int edge = -1;
    for (int e = 0; e < b->m_E.Count(); ++e) {
        const ON_3dPoint a = b->m_E[e].PointAtStart(), z = b->m_E[e].PointAtEnd();
        if (std::abs(a.y) < 1e-9 && std::abs(z.y) < 1e-9 && std::abs(a.z) < 1e-9 && std::abs(z.z) < 1e-9) edge = e;
    }
    CHECK(edge >= 0);
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(20, 20, 0), 2)));
    s.doc.select(circle);
    s.type({"OrientCrvToEdge"});
    CHECK(s.run.active() && s.run.prompt().curveUnderCursor);
    s.run.input(dn::Input::pickedEdge(box, edge, P(5, 0, 0)));
    CHECK(s.run.active());
    // The preview follows the cursor along the edge.
    const dn::Preview pv = s.run.preview(P(3, 0.5, 0));
    CHECK(!pv.shapes.empty() && !pv.markers.empty() && near(pv.markers[0], P(3, 0, 0)));
    s.run.input(dn::Input::pickedEdge(box, edge, P(5, 0, 0)));
    CHECK(!s.run.active());  // Copy=No: one placement ends it
    const ON_Curve* c = s.curve(circle);
    ON_Plane pl;
    CHECK(c && c->IsPlanar(&pl, 1e-6));
    CHECK(std::abs(std::abs(pl.zaxis * ON_3dVector::XAxis) - 1) < 1e-6);  // square to the edge
    CHECK(near(c->BoundingBox().Center(), P(5, 0, 0)));                 // its centre on the edge
    ON_Arc got;
    CHECK(c->IsArc(nullptr, &got, 1e-6) && got.IsCircle() && std::abs(got.Radius() - 2) < 1e-6);
    CHECK(s.doc.objects().size() == 2);
    // Copy=Yes: several, each its own step.
    s.doc.select(circle);
    s.type({"OrientCrvToEdge"});
    s.run.input(dn::Input::pickedEdge(box, edge, P(5, 0, 0)));
    s.type({"Copy"});
    s.run.input(dn::Input::pickedEdge(box, edge, P(2, 0, 0)));
    s.run.input(dn::Input::pickedEdge(box, edge, P(8, 0, 0)));
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 4);
    CHECK(s.doc.undo());
    CHECK(s.doc.objects().size() == 3);
}

TEST(uvn_4_fixed_length_edit_keeps_length)
{
    Session s;
    ON_NurbsCurve n(3, false, 4, 5);
    n.MakeClampedUniformKnotVector(1.0);
    const ON_3dPoint pts[5] = {P(0, 0), P(2, 3), P(5, -1), P(8, 2), P(10, 0)};
    for (int i = 0; i < 5; ++i) n.SetCV(i, pts[i]);
    n.Transform(ON_Xform::ScaleTransformation(ON_3dPoint::Origin, 10 / lengthOf(n)));
    CHECK(std::abs(lengthOf(n) - 10) < 1e-9);
    const auto id = s.doc.add(n);
    const ON_3dPoint cv2 = s.cps(id)[2];
    s.doc.select(id);
    s.type({"FixedLengthCrvEdit"});
    CHECK(s.run.active() && s.doc.pointsOn(id));
    s.run.input(dn::Input::picked(cv2 + ON_3dVector(0.01, 0, 0)));  // a click by the third point
    const ON_3dPoint to = cv2 + ON_3dVector(0, 3, 0);
    const dn::Preview pv = s.run.preview(to);
    CHECK(pv.curves.size() == 1 && pv.readout.find("Length 10.00") != std::string::npos);
    s.run.input(dn::Input::picked(to));
    CHECK(s.run.active());
    CHECK(std::abs(lengthOf(*s.curve(id)) - 10) < 1e-6);
    CHECK(near(s.cps(id)[2], to));  // the point stays where it was put
    // Again, dragged far out: still 10 long.
    s.run.input(dn::Input::picked(s.cps(id)[0]));
    s.run.input(dn::Input::picked(P(-30, 10, 0)));
    CHECK(std::abs(lengthOf(*s.curve(id)) - 10) < 1e-6);
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && !s.doc.pointsOn(id));
    CHECK(s.doc.undo());
    CHECK(near(s.cps(id)[2], to));
    CHECK(s.doc.undo());
    CHECK(near(s.cps(id)[2], cv2));
    // fixedLengthEdit itself: the point given back where it was put, length kept.
    auto c = dn::fixedLengthEdit(n, 4, P(12, 4, 0), 10);
    CHECK(c && std::abs(lengthOf(*c) - 10) < 1e-6);
}

TEST(uvn_5_scale_nu_box)
{
    Session s;
    const auto id = s.box(P(0, 0, 0), P(4, 4, 4));
    s.doc.select(id);
    s.type({"ScaleNU", "0,0,0", "2", "1", "0.5"});
    CHECK(!s.run.active());
    ON_BoundingBox bb = s.doc.find(id)->geometry->BoundingBox();
    CHECK(near(bb.m_min, P(0, 0, 0)) && near(bb.m_max, P(8, 4, 2)));
    const auto* b = ON_Brep::Cast(s.doc.find(id)->geometry.get());
    CHECK(b && b->IsValid() && b->IsSolid());
    // All three at once, about another point, as a copy.
    s.doc.select(id);
    s.type({"ScaleNU", "Copy", "8,4,2", "0.5,0.5,2"});
    CHECK(s.doc.objects().size() == 2);
    bb = s.doc.objects().back().geometry->BoundingBox();
    CHECK(near(bb.m_min, P(4, 2, -2)) && near(bb.m_max, P(8, 4, 2)));
    CHECK(s.saidText("Scaled ×0.5, ×0.5, ×2."));
}

TEST(uvn_6_splop_box_on_sphere)
{
    Session s;
    ON_Brep* sp = ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 10));
    const auto sphere = s.doc.add(*sp);
    delete sp;
    const auto box = s.box(P(29.5, -0.5, 0), P(30.5, 0.5, 1));  // its bottom centre at (30, 0, 0)
    s.doc.select(box);
    s.type({"Splop", "30,0,0", "0.5"});
    CHECK(s.run.active() && s.run.prompt().pickFaces);
    const double h = 10 / std::sqrt(2.0);
    const ON_3dPoint at = P(h, 0, h);
    s.run.input(dn::Input::pickedFace(sphere, 0, at));
    CHECK(s.run.active() && s.run.prompt().hoverFace);
    s.run.input(dn::Input::picked(at));
    CHECK(s.run.active());  // Copy=Yes: it waits for more
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active());
    CHECK(s.doc.objects().size() == 3);  // the original kept
    const auto* copy = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    const auto* orig = ON_Brep::Cast(s.doc.find(box)->geometry.get());
    CHECK(copy && orig && copy->m_V.Count() == 8);
    // The bottom four corners' middle at the point, the top four's one unit out along the sphere's normal.
    ON_3dVector bottom(0, 0, 0), top(0, 0, 0);
    for (int i = 0; i < 8; ++i) {
        const bool low = orig->m_V[i].point.z < 0.5;
        (low ? bottom : top) += ON_3dVector(copy->m_V[i].point) / 4;
    }
    const ON_3dVector normal(std::sqrt(0.5), 0, std::sqrt(0.5));
    CHECK(near(ON_3dPoint(bottom), at, 1e-6));
    CHECK(near(ON_3dPoint(top), at + normal, 1e-6));
    CHECK(near(orig->BoundingBox().Center(), P(30, 0, 0.5)));

    // Copy=No moves it; Scale 2 doubles it; a clicked sphere gives the reference. Rigid=No bends it onto the surface.
    s.doc.setSelection({box});
    s.type({"Splop", "30,0,0", "0.5"});
    s.run.input(dn::Input::pickedFace(sphere, 0, P(0, 0, 10)));
    s.type({"Copy", "Scale", "2"});
    s.run.input(dn::Input::picked(P(0, 0, 10)));
    CHECK(!s.run.active());
    const ON_BoundingBox moved = s.doc.find(box)->geometry->BoundingBox();
    // (At the pole the frame is taken a hair inside the surface, so to within 1e-4.)
    CHECK(std::abs(moved.m_min.z - 10) < 1e-4 && std::abs(moved.m_max.z - 12) < 1e-4);
    CHECK(near(moved.Center(), P(0, 0, 11), 1e-4));
    CHECK(moved.m_max.x - moved.m_min.x > 1.99);  // twice the size
    CHECK(s.doc.undo());
    s.doc.setSelection({box});
    s.type({"Splop", "30,0,0", "0.5"});
    s.run.input(dn::Input::pickedFace(sphere, 0, at));
    s.type({"Rigid"});
    s.run.input(dn::Input::picked(P(0, 0, 10)));
    s.run.input(dn::Input::enter());
    const auto* bent = ON_Brep::Cast(s.doc.objects().back().geometry.get());
    CHECK(bent && bent->IsValid());
    // Its bottom face now follows the sphere: every point of it about 10 from the centre.
    const ON_BoundingBox bb = bent->BoundingBox();
    CHECK(std::abs(bb.m_min.z - std::sqrt(100 - 0.5)) < 0.05 && bb.m_max.z > 10.9);
}

TEST(uvn_7_maelstrom_lines)
{
    Session s;
    const auto inner = s.doc.add(ON_LineCurve(P(0.5, 0, 0), P(1, 0, 0)));
    const auto mid = s.doc.add(ON_LineCurve(P(4, 0, 0), P(6, 0, 0)));
    const auto outer = s.doc.add(ON_LineCurve(P(12, 0, 0), P(15, 0, 0)));
    s.doc.setSelection({inner, mid, outer});
    s.type({"Maelstrom", "0,0,0", "10", "90"});
    CHECK(!s.run.active());
    // By the centre nearly a quarter turn.
    const ON_3dPoint a = s.curve(inner)->PointAtStart();
    const double turned = std::atan2(a.y, a.x) * 180 / ON_PI;
    CHECK(turned > 85 && turned <= 90);
    CHECK(std::abs(ON_3dVector(a).Length() - 0.5) < 1e-6);
    // Half way out, less.
    const ON_3dPoint m = s.curve(mid)->PointAtStart();
    const double t2 = std::atan2(m.y, m.x) * 180 / ON_PI;
    CHECK(t2 > 20 && t2 < turned);
    // Outside the radius: not moved at all.
    CHECK(near(s.curve(outer)->PointAtStart(), P(12, 0, 0), 1e-12) && near(s.curve(outer)->PointAtEnd(), P(15, 0, 0), 1e-12));
    // The share: 1 at the axis, 0 at the radius and past it.
    CHECK(dn::maelstromShare(0, 10) == 1 && dn::maelstromShare(10, 10) == 0 && dn::maelstromShare(11, 10) == 0);
    CHECK(s.doc.undo());
    CHECK(near(s.curve(inner)->PointAtStart(), P(0.5, 0, 0)));
}
