// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OrientOnCrv (docs/commands/orient_on_crv.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/OrientOnCrv.h"
#include "core/Picking.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }
// A box sx by sy by sz standing on the origin (its bottom's middle there).
std::unique_ptr<ON_Brep> box(double sx = 2, double sy = 1, double sz = 1)
{
    const double a = sx / 2, b = sy / 2;
    ON_3dPoint c[8] = {P(-a, -b, 0), P(a, -b, 0), P(a, b, 0), P(-a, b, 0), P(-a, -b, sz), P(a, -b, sz), P(a, b, sz), P(-a, b, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId thing = 0;
    std::string said;
    Session()
    {
        run.onMessage([this](const std::string& m) { said += m + "\n"; });
    }
    // The box (unless something else is given) selected, the command started, the base point at the origin.
    void begin(dn::ObjectId what = 0)
    {
        if (!what) {
            if (!thing) thing = doc.add(*box());
            what = thing;
        }
        doc.setSelection({what});
        run.typed("OrientOnCrv");
        run.typed("0,0,0");
    }
    // One placed on curve object `c` at p, then Enter.
    void placeOn(dn::ObjectId c, const ON_3dPoint& p, int edge = -1)
    {
        run.input(dn::Input::pickedEdge(c, edge, p));
        run.input(dn::Input::enter());
    }
    ON_BoundingBox lastBox()
    {
        ON_BoundingBox bb;
        doc.objects().back().geometry->GetTightBoundingBox(bb);
        return bb;
    }
};
bool spans(const ON_BoundingBox& bb, int axis, double lo, double hi)
{
    return near(bb.m_min[axis], lo, 1e-5) && near(bb.m_max[axis], hi, 1e-5);
}
}  // namespace

TEST(orient_on_crv_lines)
{
    Session s;
    const auto alongX = s.doc.add(ON_LineCurve(P(-20, 0), P(20, 0)));
    const auto alongY = s.doc.add(ON_LineCurve(P(30, -20), P(30, 20)));
    // 1: on the x line at (5, 0, 0): the bottom's middle there, the same way round.
    s.begin();
    CHECK(s.run.active() && s.run.prompt().curveUnderCursor);
    s.placeOn(alongX, P(5, 0, 0));
    ON_BoundingBox bb = s.lastBox();
    CHECK(spans(bb, 0, 4, 6) && spans(bb, 1, -0.5, 0.5) && spans(bb, 2, 0, 1));
    // 2: on the y line: turned a quarter about z, long side along y, still standing.
    s.begin();
    s.placeOn(alongY, P(30, 5, 0));
    bb = s.lastBox();
    CHECK(spans(bb, 0, 29.5, 30.5) && spans(bb, 1, 4, 6) && spans(bb, 2, 0, 1));
    // A point off the line goes onto the line (its nearest point).
    s.begin();
    s.placeOn(alongX, P(-7, 0.2, 0.1));
    bb = s.lastBox();
    CHECK(spans(bb, 0, -8, -6) && spans(bb, 2, 0, 1));
}

TEST(orient_on_crv_circle_and_upright)
{
    Session s;
    // 3: on a circle of radius 10 at its top (0, 10, 0): long side along the tangent there (x), standing.
    const auto circle = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 10)));
    s.begin();
    s.placeOn(circle, P(0, 10, 0));
    ON_BoundingBox bb = s.lastBox();
    CHECK(spans(bb, 0, -1, 1) && spans(bb, 1, 9.5, 10.5) && spans(bb, 2, 0, 1));
    // 5: on an upright line: no failure; long side up the line, the box's up along the plane's y, its width along x.
    const auto upright = s.doc.add(ON_LineCurve(P(50, 0, -20), P(50, 0, 20)));
    s.begin();
    s.placeOn(upright, P(50, 0, 3));
    bb = s.lastBox();
    CHECK(spans(bb, 2, 2, 4) && spans(bb, 1, 0, 1) && spans(bb, 0, 49.5, 50.5));
}

TEST(orient_on_crv_perpendicular)
{
    // 4: a profile drawn in Top (a circle of radius 1 round the origin) stands square to an x line.
    Session s;
    const auto alongX = s.doc.add(ON_LineCurve(P(-20, 0), P(20, 0)));
    const auto profile = s.doc.add(ON_ArcCurve(ON_Circle(P(0, 0), 1)));
    s.begin(profile);
    s.run.typed("Perpendicular");
    s.placeOn(alongX, P(5, 0, 0));
    ON_BoundingBox bb = s.lastBox();
    CHECK(spans(bb, 0, 5, 5) && spans(bb, 1, -1, 1) && spans(bb, 2, -1, 1));
    // Its front (the plane's +y) is now up; its side (+x) is to the curve's left (+y).
    ON_Plane f;
    CHECK(dn::curveFrameAt(ON_LineCurve(P(-20, 0), P(20, 0)), P(5, 0, 0), ON_xy_plane, true, false, 0, f));
    CHECK(near(f.zaxis.x, 1) && near(f.yaxis.z, 1) && near(f.xaxis.y, 1));
}

TEST(orient_on_crv_flip_angle)
{
    // 6: Flip runs the other way along the curve; Angle turns about it.
    const ON_LineCurve line(P(-20, 0), P(20, 0));
    ON_Plane f;
    CHECK(dn::curveFrameAt(line, P(5, 0, 0), ON_xy_plane, false, true, 0, f));
    CHECK(near(f.xaxis.x, -1) && near(f.zaxis.z, 1));
    CHECK(dn::curveFrameAt(line, P(5, 0, 0), ON_xy_plane, false, false, 90, f));
    CHECK(near(f.xaxis.x, 1) && near(std::abs(f.zaxis.y), 1));
    Session s;
    const auto alongX = s.doc.add(line);
    s.begin();
    s.run.typed("Angle");
    s.run.typed("90");
    s.placeOn(alongX, P(5, 0, 0));
    ON_BoundingBox bb = s.lastBox();
    CHECK(spans(bb, 0, 4, 6) && spans(bb, 2, -0.5, 0.5) && near(bb.m_max.y - bb.m_min.y, 1, 1e-5));
}

TEST(orient_on_crv_edge_copy_undo)
{
    Session s;
    // 7: on an edge of a big box (its top front edge, along x at y -5, z 10).
    const auto big = s.doc.add(*box(10, 10, 10));
    const auto* b = ON_Brep::Cast(s.doc.find(big)->geometry.get());
    int edge = -1;
    for (int i = 0; i < b->m_E.Count(); ++i) {
        const ON_3dPoint a = b->m_E[i].PointAtStart(), c = b->m_E[i].PointAtEnd();
        if (near(a.z, 10) && near(c.z, 10) && near(a.y, -5) && near(c.y, -5)) edge = i;
    }
    CHECK(edge >= 0);
    s.begin();
    s.placeOn(big, P(1, -5, 10), edge);
    ON_BoundingBox bb = s.lastBox();
    CHECK(spans(bb, 0, 0, 2) && spans(bb, 1, -5.5, -4.5) && spans(bb, 2, 10, 11));
    // 9: three placed in one go, one undo takes all three away.
    const auto alongX = s.doc.add(ON_LineCurve(P(-20, 30), P(20, 30)));
    const size_t before = s.doc.objects().size();
    s.begin();
    for (double x : {-5.0, 0.0, 5.0}) s.run.input(dn::Input::pickedEdge(alongX, -1, P(x, 30, 0)));
    s.run.input(dn::Input::enter());
    CHECK(!s.run.active() && s.doc.objects().size() == before + 3 && s.said.find("3 objects set.") != std::string::npos);
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == before);
    // The objects being placed are not a place to put them.
    s.begin();
    s.run.input(dn::Input::pickedEdge(s.thing, 0, P(1, 0.5, 0)));
    CHECK(s.run.active() && s.doc.objects().size() == before);
    s.run.input(dn::Input::escape());
    // 8: Copy=No moves the box itself.
    s.begin();
    s.run.typed("Copy");
    s.run.input(dn::Input::pickedEdge(alongX, -1, P(10, 30, 0)));
    CHECK(!s.run.active() && s.doc.objects().size() == before);
    ON_BoundingBox moved;
    s.doc.find(s.thing)->geometry->GetTightBoundingBox(moved);
    CHECK(spans(moved, 0, 9, 11) && spans(moved, 1, 29.5, 30.5));
}

TEST(orient_on_crv_pick_under_cursor)
{
    // The curve or edge under the cursor, passing over the objects being placed (Top view, 10 pixels a unit).
    dn::Document doc;
    const auto line = doc.add(ON_LineCurve(P(-20, 0), P(20, 0)));
    const auto placed = doc.add(ON_LineCurve(P(-20, 0.1), P(20, 0.1)));
    const auto cube = doc.add(*box(4, 4, 4));
    auto project = [](const ON_3dPoint& p) { return ON_2dPoint(500 + 10 * p.x, 500 - 10 * p.y); };
    dn::SubRef r = dn::pickCurveOrEdge(doc, project, ON_2dPoint(600, 499), 6, {});
    CHECK(r && r.id == placed && r.index == -1);
    r = dn::pickCurveOrEdge(doc, project, ON_2dPoint(600, 499), 6, {placed});
    CHECK(r && r.id == line && near(r.at.x, 10));
    r = dn::pickCurveOrEdge(doc, project, ON_2dPoint(500, 480), 6, {});  // the cube's side at y 2
    CHECK(r && r.id == cube && r.index >= 0);
    CHECK(!dn::pickCurveOrEdge(doc, project, ON_2dPoint(800, 800), 6, {}));
}
