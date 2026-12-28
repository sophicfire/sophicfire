// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Clipping planes (docs/commands/clipping_planes.md, section 5).
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <string>

#include "core/ClippingPlane.h"
#include "core/CommandRunner.h"
#include "core/File3dm.h"
#include "core/Picking.h"
#include "core/Snap.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// Draws a clipping plane with the command: two corners on the construction plane.
dn::ObjectId drawPlane(dn::Document& doc, dn::CommandRunner& run, const ON_3dPoint& a, const ON_3dPoint& b)
{
    run.typed("ClippingPlane");
    run.input(dn::Input::picked(a));
    run.input(dn::Input::picked(b));
    const auto sel = doc.selected();
    return sel.size() == 1 ? sel.front() : 0;
}

const ON_ClippingPlaneSurface* planeOf(const dn::Document& doc, dn::ObjectId id) { return dn::asClippingPlane(*doc.find(id)->geometry); }

std::string tempPath(const char* name)
{
    const char* dir = std::getenv("TMPDIR");
    return std::string(dir ? dir : "/tmp") + "/" + name;
}

}  // namespace

// 1: a plane through the middle of a box clips half of it in the active viewport only.
TEST(clipping_plane_1_half_in_active_viewport)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    int active = 2;  // Front
    run.setActiveViewport([&] { return active; });
    // A Front-view construction plane (world xz, its normal -y... as Front's: x right, z up).
    ON_Plane front(P(0, 0, 0), ON_3dVector::XAxis, ON_3dVector::ZAxis);
    run.setCPlane(front);
    const dn::ObjectId id = drawPlane(doc, run, P(-20, 0, -20), P(20, 0, 20));
    CHECK(id != 0);
    const auto* cp = planeOf(doc, id);
    CHECK(cp != nullptr);
    if (!cp) return;
    // Its normal along the construction plane's z (the side cut away).
    CHECK(cp->m_clipping_plane.m_plane.zaxis * front.zaxis > 0.999);
    CHECK(dn::isOnIn(*cp, doc.viewportIds()[2]));
    CHECK(!dn::isOnIn(*cp, doc.viewportIds()[1]));
    const auto inFront = dn::activeClippingPlanes(doc, doc.viewportIds()[2]);
    const auto inPersp = dn::activeClippingPlanes(doc, doc.viewportIds()[1]);
    CHECK(inFront.size() == 1 && inPersp.empty());
    // Front's z is -y: points at negative y are cut away, positive y kept.
    CHECK(dn::clippedAway(inFront, P(0, -5, 0)));
    CHECK(!dn::clippedAway(inFront, P(0, 5, 0)));
    CHECK(!dn::clippedAway(inPersp, P(0, -5, 0)));
    // A segment across it keeps the part on the kept side.
    ON_3dPoint a = P(0, -10, 0), b = P(0, 10, 0);
    CHECK(dn::clipSegment(inFront, a, b));
    CHECK(std::abs(a.y) < 1e-9 && std::abs(b.y - 10) < 1e-9);
    ON_3dPoint c = P(0, -10, 0), d = P(1, -3, 0);
    CHECK(!dn::clipSegment(inFront, c, d));
    // It draws as a rectangle with an arrow; it is no surface to mesh.
    CHECK(dn::wireframe(*doc.find(id)->geometry).size() == 4);
    CHECK(dn::canShow(*doc.find(id)->geometry));
}

// 3: Disable and Enable switch it in the active viewport; one undo step each.
TEST(clipping_plane_3_disable_enable)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    int active = 1;
    run.setActiveViewport([&] { return active; });
    const dn::ObjectId id = drawPlane(doc, run, P(-5, -5), P(5, 5));
    CHECK(dn::isOnIn(*planeOf(doc, id), doc.viewportIds()[1]));
    doc.setSelection({id});
    run.typed("DisableClippingPlane");
    CHECK(!dn::isOnIn(*planeOf(doc, id), doc.viewportIds()[1]));
    CHECK(dn::activeClippingPlanes(doc, doc.viewportIds()[1]).empty());
    // Enable in another viewport, picking it after the command starts.
    active = 0;
    run.typed("EnableClippingPlane");
    CHECK(run.active() && run.prompt().selectObjects);
    doc.setSelection({id});
    run.input(dn::Input::enter());
    CHECK(dn::isOnIn(*planeOf(doc, id), doc.viewportIds()[0]));
    CHECK(!dn::isOnIn(*planeOf(doc, id), doc.viewportIds()[1]));
    CHECK(doc.undo());
    CHECK(!dn::isOnIn(*planeOf(doc, id), doc.viewportIds()[0]));
    // Viewports=All.
    doc.clearSelection();
    run.typed("EnableClippingPlane");
    doc.setSelection({id});
    run.input(dn::Input::typed("Viewports"));
    run.input(dn::Input::enter());
    for (const ON_UUID& v : doc.viewportIds()) CHECK(dn::isOnIn(*planeOf(doc, id), v));
    // Remembered for the next run; back to Current for the other tests (a run that ends sets it).
    run.typed("ClippingPlane");
    CHECK(run.promptLine().find("Viewports=All") != std::string::npos);
    run.input(dn::Input::escape());
    doc.clearSelection();
    run.typed("EnableClippingPlane");
    run.input(dn::Input::typed("Viewports"));
    doc.setSelection({id});
    run.input(dn::Input::enter());
    run.typed("ClippingPlane");
    CHECK(run.promptLine().find("Viewports=Current") != std::string::npos);
    run.input(dn::Input::escape());
}

// 4: what is cut away cannot be picked: a projector that hides cut-away points.
TEST(clipping_plane_4_no_picking_cut_away)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.setActiveViewport([] { return 1; });
    const dn::ObjectId cut = drawPlane(doc, run, P(-50, -50), P(50, 50));  // cuts away z > 0
    doc.clearSelection();
    const auto below = doc.add(ON_LineCurve(P(0, 0, -5), P(10, 0, -5)));
    const auto above = doc.add(ON_LineCurve(P(0, 2, 5), P(10, 2, 5)));
    const auto planes = dn::activeClippingPlanes(doc, doc.viewportIds()[1]);
    // A Top projection that gives no place to what is cut away (as the window's projector does).
    dn::Projector project = [&](const ON_3dPoint& p) {
        if (dn::clippedAway(planes, p)) return ON_2dPoint(ON_DBL_QNAN, ON_DBL_QNAN);
        return ON_2dPoint(p.x * 10, -p.y * 10);
    };
    CHECK(dn::pickNearest(doc, project, ON_2dPoint(50, 0), 6) == below);
    CHECK(dn::pickNearest(doc, project, ON_2dPoint(50, -20), 6) == 0);  // the one above is cut away
    const auto boxed = dn::pickInRect(doc, project, ON_2dPoint(-20, -40), ON_2dPoint(120, 20), false);
    CHECK(std::find(boxed.begin(), boxed.end(), above) == boxed.end());
    CHECK(std::find(boxed.begin(), boxed.end(), below) != boxed.end());
    (void)cut;
}

// 2, 5: a moved plane clips where it is moved to; two planes clip both ways; at most eight count.
TEST(clipping_plane_5_two_and_moving)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.setActiveViewport([] { return 1; });
    const dn::ObjectId a = drawPlane(doc, run, P(-5, -5), P(5, 5));  // cuts z > 0
    run.setCPlane(ON_Plane(P(0, 0, 0), -ON_3dVector::XAxis, ON_3dVector::YAxis));  // its z is -z: cuts z < 0
    const dn::ObjectId b = drawPlane(doc, run, P(-5, -5), P(5, 5));
    auto planes = dn::activeClippingPlanes(doc, doc.viewportIds()[1]);
    CHECK(planes.size() == 2);
    CHECK(dn::clippedAway(planes, P(0, 0, 1)) && dn::clippedAway(planes, P(0, 0, -1)));
    // Dragged (the gumball) 3 down: z in (-3, 0] is cut by the first now... the planes as moved.
    const ON_Xform down = ON_Xform::TranslationTransformation(0, 0, -3);
    planes = dn::activeClippingPlanes(doc, doc.viewportIds()[1], {b}, down);
    CHECK(!dn::clippedAway(planes, P(0, 0, -1)));
    CHECK(dn::clippedAway(planes, P(0, 0, -4)));
    // Moved for good: the plane goes with it.
    ON_ClippingPlaneSurface copy(*planeOf(doc, b));
    copy.Transform(down);
    CHECK(doc.replace(b, copy));
    planes = dn::activeClippingPlanes(doc, doc.viewportIds()[1]);
    CHECK(!dn::clippedAway(planes, P(0, 0, -2)) && dn::clippedAway(planes, P(0, 0, -4)));
    for (int i = 0; i < 9; ++i) drawPlane(doc, run, P(-1, -1), P(1, 1));
    CHECK(int(dn::activeClippingPlanes(doc, doc.viewportIds()[1]).size()) == dn::kMaxClippingPlanes);
    (void)a;
}

// SelClippingPlane and SelClippingPlaneInViewport.
TEST(clipping_plane_select)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    int active = 1;
    run.setActiveViewport([&] { return active; });
    const dn::ObjectId a = drawPlane(doc, run, P(-5, -5), P(5, 5));
    active = 0;
    const dn::ObjectId b = drawPlane(doc, run, P(-5, -5), P(5, 5));
    const auto line = doc.add(ON_LineCurve(P(0, 0), P(1, 1)));
    doc.clearSelection();
    run.typed("SelClippingPlane");
    CHECK(doc.isSelected(a) && doc.isSelected(b) && !doc.isSelected(line));
    doc.clearSelection();
    active = 1;
    run.typed("SelClippingPlaneInViewport");
    CHECK(doc.isSelected(a) && !doc.isSelected(b));
    // Clipping planes are not taken by kind filters (only where any kind is).
    CHECK(!dn::selectKindAllows(dn::SelectSurfaces, *doc.find(a)->geometry));
}

// 6: saved and read back: still a clipping plane, on in the same viewport (by its id, the views written with them).
TEST(clipping_plane_6_file)
{
    dn::initOpenNurbs();
    dn::Document doc;
    dn::CommandRunner run(doc);
    run.setActiveViewport([] { return 2; });
    const dn::ObjectId id = drawPlane(doc, run, P(-5, -5), P(5, 5));
    CHECK(id != 0);
    const ON_UUID front = doc.viewportIds()[2];
    const std::string path = tempPath("dnurbs_clipping_plane_test.3dm");
    std::string error;
    CHECK(dn::write3dm(doc, path, &error));
    dn::Document back;
    CHECK(dn::read3dm(back, path, &error));
    std::remove(path.c_str());
    const dn::Object* o = nullptr;
    for (const auto& ob : back.objects())
        if (dn::isClippingPlane(*ob.geometry)) o = &ob;
    CHECK(o != nullptr);
    if (!o) return;
    CHECK(back.viewportIds().size() == 4 && back.viewportIds()[2] == front);
    CHECK(dn::isOnIn(*dn::asClippingPlane(*o->geometry), back.viewportIds()[2]));
    CHECK(!dn::isOnIn(*dn::asClippingPlane(*o->geometry), back.viewportIds()[1]));
}

// The user, 2026-11-15: a clipping plane drawn on a face lies in the face's plane (its axes as drawing on a face, its arrow
// the face's normal); PointsOn gives its four corners, and moving one resizes it in its own plane.
#include "core/ControlPoints.h"
TEST(clipping_plane_on_a_face_and_its_corners)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    ON_3dPoint c[8] = {ON_3dPoint(0, 0, 0), ON_3dPoint(10, 0, 0), ON_3dPoint(10, 10, 0), ON_3dPoint(0, 10, 0),
                       ON_3dPoint(0, 0, 10), ON_3dPoint(10, 0, 10), ON_3dPoint(10, 10, 10), ON_3dPoint(0, 10, 10)};
    std::unique_ptr<ON_Brep> box(ON_BrepBox(c));
    const dn::ObjectId bid = doc.add(*box);
    // The front face (y = 0) of the box: find it.
    int front = -1;
    for (int f = 0; f < box->m_F.Count(); ++f) {
        ON_Plane pl;
        if (box->m_F[f].SurfaceOf()->IsPlanar(&pl) && std::abs(pl.origin.y) < 1e-9 && std::abs(std::abs(pl.zaxis.y) - 1) < 1e-9) front = f;
    }
    CHECK(front >= 0);
    run.typed("ClippingPlane");
    run.input(dn::Input::pickedFace(bid, front, ON_3dPoint(2, 0, 2)));
    run.input(dn::Input::picked(ON_3dPoint(8, 0, 7)));
    const ON_ClippingPlaneSurface* cp = nullptr;
    dn::ObjectId cid = 0;
    for (const auto& o : doc.objects())
        if (const auto* x = ON_ClippingPlaneSurface::Cast(o.geometry.get())) cp = x, cid = o.id;
    CHECK(cp != nullptr);
    if (!cp) return;
    // In the face's plane, its arrow out of the face (-y), a 6 x 5 rectangle.
    CHECK(std::abs(cp->m_plane.origin.y) < 1e-9 && cp->m_plane.zaxis.y < -0.999);
    const auto corners = dn::controlPoints(*cp);
    CHECK(corners.size() == 4);
    double area = 0;
    if (corners.size() == 4) area = corners[0].DistanceTo(corners[1]) * corners[0].DistanceTo(corners[2]);
    CHECK(std::abs(area - 30) < 1e-6);
    // A corner moved out (and off the plane): the rectangle grows in its own plane.
    auto moved = corners;
    moved[3] = moved[3] + ON_3dVector(2, 5, 2);
    auto g = dn::withControlPoints(*cp, moved, 0.001);
    const auto* grown = g ? ON_ClippingPlaneSurface::Cast(g.get()) : nullptr;
    CHECK(grown && std::abs(grown->m_plane.origin.y) < 1e-9);
    if (grown) {
        const auto nc = dn::controlPoints(*grown);
        CHECK(std::abs(nc[0].DistanceTo(nc[1]) * nc[0].DistanceTo(nc[2]) - 8 * 7) < 1e-6);
    }
    (void)cid;
}

// The user (2026-12-27): object snaps on a clipping plane's frame, as on a cage's.
TEST(clipping_plane_osnap_on_the_frame)
{
    const dn::Projector top = [](const ON_3dPoint& p) { return ON_2dPoint(500 + 20 * p.x, 500 - 20 * p.y); };
    auto near = [&](double x, double y, double dx, double dy) { return ON_2dPoint(500 + 20 * x + dx, 500 - 20 * y + dy); };
    dn::Document doc;
    dn::CommandRunner run(doc);
    const dn::ObjectId id = drawPlane(doc, run, P(-10, -6), P(10, 6));
    CHECK(id != 0);
    if (!id) return;
    dn::SnapSettings s;  // End, Mid, Int, Near
    dn::SnapResult r = dn::findSnap(doc, top, near(10, 6, 3, 2), s);
    CHECK(r.kind == dn::SnapKind::End && r.point.DistanceTo(P(10, 6)) < 1e-9);
    r = dn::findSnap(doc, top, near(0, -6, 2, 3), s);
    CHECK(r.kind == dn::SnapKind::Mid && r.point.DistanceTo(P(0, -6)) < 1e-9);
    r = dn::findSnap(doc, top, near(4, 6, 0, 4), s);
    CHECK(r.kind == dn::SnapKind::Near && r.point.DistanceTo(P(4, 6)) < 1e-6);
    CHECK(!dn::findSnap(doc, top, near(0, 0, 0, 0), s));  // the arrow is nothing to snap to
    CHECK(!dn::findSnap(doc, top, near(10, 6, 3, 2), s, std::nullopt, {}, {}, {id}));
    // A line crossing its side: Int.
    doc.add(ON_LineCurve(P(6, 0), P(6, 16)));
    r = dn::findSnap(doc, top, near(6, 6, 2, 2), s);
    CHECK(r.kind == dn::SnapKind::Int && r.point.DistanceTo(P(6, 6)) < 1e-9);

    // Tilted every way, on in the view: its own frame is never cut away by it.
    for (int k = 1; k <= 60; ++k) {
        ON_Plane pl(P(31.7 * k, -12.3 * k, 7.1 * k), ON_3dVector(std::sin(k), std::cos(1.7 * k), std::sin(0.3 * k) + 0.2));
        ON_PlaneEquation e;
        CHECK(e.Create(pl.origin, pl.zaxis));
        const auto c = dn::makeClippingPlane(pl, -500.0 / k, 900.0 / k, -300, 200, doc.viewportIds());
        const auto frame = dn::clippingPlaneLines(c).front();
        for (size_t i = 0; i + 1 < frame.size(); ++i)
            for (const double t : {0.0, 0.31, 0.5}) CHECK(!dn::clippedAway({e}, frame[i] + (frame[i + 1] - frame[i]) * t));
        CHECK(dn::clippedAway({e}, pl.PointAt(3, 4, 1e-4)));
    }
}
