// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// OrientOnSrf (docs/commands/orient_on_srf.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
bool near(double a, double b, double tol = 1e-6) { return std::abs(a - b) < tol; }
// A box sx by sy by sz standing on the origin (its bottom's middle there).
std::unique_ptr<ON_Brep> box(double sx = 2, double sy = 2, double sz = 1)
{
    const double a = sx / 2, b = sy / 2;
    ON_3dPoint c[8] = {P(-a, -b, 0), P(a, -b, 0), P(a, b, 0), P(-a, b, 0), P(-a, -b, sz), P(a, -b, sz), P(a, b, sz), P(-a, b, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::unique_ptr<ON_Brep> plane(const ON_Plane& pl)
{
    auto* ps = new ON_PlaneSurface(pl);
    ps->SetExtents(0, ON_Interval(-20, 20), true);
    ps->SetExtents(1, ON_Interval(-20, 20), true);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* s = ps;
    b->Create(s);
    return b;
}
ON_BoundingBox boxOf(const dn::Document& doc, dn::ObjectId id)
{
    ON_BoundingBox bb;
    doc.find(id)->geometry->GetTightBoundingBox(bb);
    return bb;
}
struct Session {
    dn::Document doc;
    dn::CommandRunner run{doc};
    dn::ObjectId thing = 0;
    // The box selected, the command started, the base point at the origin.
    void begin(double sx = 2)
    {
        if (!thing) thing = doc.add(*box(sx));
        doc.setSelection({thing});
        run.typed("OrientOnSrf");
        run.typed("0,0,0");
    }
    const ON_Geometry* last() { return doc.objects().back().geometry.get(); }
};
}  // namespace

TEST(orient_on_srf_planes)
{
    Session s;
    ON_Plane up = ON_xy_plane;
    up.SetOrigin(P(0, 0, 5));
    const auto flat = s.doc.add(*plane(up));
    // 1: onto z 5 at (3, 4, 5): the bottom's middle there, same way up.
    s.begin();
    CHECK(s.run.active() && s.run.prompt().faceUnderCursor);
    s.run.input(dn::Input::pickedFace(flat, 0, P(3, 4, 5)));
    CHECK(s.run.active());  // Copy=Yes: more may follow
    s.run.input(dn::Input::enter());
    ON_BoundingBox bb;
    s.last()->GetTightBoundingBox(bb);
    CHECK(near(bb.Center().x, 3) && near(bb.Center().y, 4) && near(bb.m_min.z, 5) && near(bb.m_max.z, 6));
    // 2: onto an upright plane facing +x (at x 10): the box's up now along +x.
    const auto wall = s.doc.add(*plane(ON_Plane(P(10, 0, 0), ON_3dVector::YAxis, ON_3dVector::ZAxis)));
    s.begin();
    s.run.input(dn::Input::pickedFace(wall, 0, P(10, 0, 3)));
    s.run.input(dn::Input::enter());
    s.last()->GetTightBoundingBox(bb);
    CHECK(near(bb.m_min.x, 10) && near(bb.m_max.x, 11) && near(bb.Center().z, 3));
    // 4: Flip: under the plane, upside down.
    s.begin();
    s.run.typed("Flip");
    s.run.input(dn::Input::pickedFace(flat, 0, P(0, 0, 5)));
    s.run.input(dn::Input::enter());
    s.last()->GetTightBoundingBox(bb);
    CHECK(near(bb.m_max.z, 5) && near(bb.m_min.z, 4));
}

TEST(orient_on_srf_sphere_angle_copy)
{
    Session s;
    std::unique_ptr<ON_Brep> ball(ON_BrepSphere(ON_Sphere(ON_3dPoint::Origin, 10)));
    const auto sphere = s.doc.add(*ball);
    // 3: on a sphere at its top and at (10, 0, 0): each standing out from the middle.
    s.begin();
    s.run.input(dn::Input::pickedFace(sphere, 0, P(0, 0, 10)));
    s.run.input(dn::Input::pickedFace(sphere, 0, P(10, 0, 0)));
    s.run.input(dn::Input::enter());
    CHECK(s.doc.objects().size() == 4);
    if (s.doc.objects().size() != 4) return;
    ON_BoundingBox top, side;
    s.doc.objects()[2].geometry->GetTightBoundingBox(top);
    s.doc.objects()[3].geometry->GetTightBoundingBox(side);
    // At the top (a pole of the sphere) the frame is taken a hair away from it, and which way round is open.
    CHECK(near(top.m_min.z, 10, 1e-3) && near(top.m_max.z, 11, 1e-3) && near(top.Center().x, 0, 1e-3));
    CHECK(near(side.m_min.x, 10) && near(side.m_max.x, 11) && near(side.Center().z, 0));
    // 7: the two made in one go, undone in one step.
    s.run.typed("Undo");
    CHECK(s.doc.objects().size() == 2);
}

TEST(orient_on_srf_angle_and_move)
{
    Session s;
    ON_Plane up = ON_xy_plane;
    up.SetOrigin(P(0, 0, 5));
    const auto flat = s.doc.add(*plane(up));
    // 5: a 4 x 2 box turned 90 degrees about the normal: now 2 along x, 4 along y.
    s.begin(4);
    s.run.typed("Angle");
    s.run.typed("90");
    s.run.input(dn::Input::pickedFace(flat, 0, P(0, 0, 5)));
    s.run.input(dn::Input::enter());
    ON_BoundingBox bb;
    s.last()->GetTightBoundingBox(bb);
    CHECK(near(bb.m_max.x - bb.m_min.x, 2) && near(bb.m_max.y - bb.m_min.y, 4));
    // 6: Copy=No: the box itself moved; nothing new.
    const size_t before = s.doc.objects().size();
    s.begin(4);
    s.run.typed("Copy");
    s.run.input(dn::Input::pickedFace(flat, 0, P(7, 0, 5)));
    CHECK(!s.run.active() && s.doc.objects().size() == before);
    CHECK(near(boxOf(s.doc, s.thing).Center().x, 7) && near(boxOf(s.doc, s.thing).m_min.z, 5));
}
