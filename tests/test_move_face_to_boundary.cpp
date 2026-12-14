// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveFace ToBoundary (docs/commands/move_face_to_boundary.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MoveFace.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
bool near(double a, double b) { return std::abs(a - b) < 3e-3 * std::abs(b) + 1e-6; }
std::unique_ptr<ON_Brep> box(double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(10, 0, 0), P(10, 10, 0), P(0, 10, 0), P(0, 0, sz), P(10, 0, sz), P(10, 10, sz), P(0, 10, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
std::unique_ptr<ON_Brep> patch(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    auto* s = new ON_NurbsSurface(3, false, 2, 2, 2, 2);
    s->m_knot[0][0] = 0, s->m_knot[0][1] = 1, s->m_knot[1][0] = 0, s->m_knot[1][1] = 1;
    s->SetCV(0, 0, a);
    s->SetCV(1, 0, b);
    s->SetCV(1, 1, c);
    s->SetCV(0, 1, d);
    auto br = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    br->Create(srf);
    return br;
}
int faceAt(const ON_Brep& b, double z)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        const ON_BoundingBox bb = b.m_F[f].BoundingBox();
        if (std::abs(bb.m_min.z - z) < 1e-6 && std::abs(bb.m_max.z - z) < 1e-6) return f;
    }
    return -1;
}
}  // namespace

TEST(move_face_to_boundary_out_and_in)
{
    // 1: a 10x10x2 box's top up to a sloping plane (z 6 to 10): 800, still 6 faces (the side seams merged).
    auto b = box(2);
    auto slope = patch(P(-2, -2, 5.2), P(12, -2, 10.8), P(12, 12, 10.8), P(-2, 12, 5.2));
    auto r = dn::moveFacesToBoundary(*b, {faceAt(*b, 2)}, *slope, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(dn::meshVolume(*r.brep), 800) && r.brep->m_F.Count() == 6);
    // 2: a 10x10x10 box's top down to a sloping plane inside it (z 6 to 8): 700.
    auto t = box(10);
    auto inside = patch(P(-2, -2, 5.6), P(12, -2, 8.4), P(12, 12, 8.4), P(-2, 12, 5.6));
    auto s = dn::moveFacesToBoundary(*t, {faceAt(*t, 10)}, *inside, tol);
    CHECK(s.brep && s.brep->IsSolid() && near(dn::meshVolume(*s.brep), 700) && s.brep->m_F.Count() == 6);
}

TEST(move_face_to_boundary_refused)
{
    auto b = box(2);
    // 3: a boundary over half the face.
    auto half = patch(P(-2, -2, 8), P(5, -2, 8), P(5, 12, 8), P(-2, 12, 8));
    auto h = dn::moveFacesToBoundary(*b, {faceAt(*b, 2)}, *half, tol);
    CHECK(!h.brep && !h.why.empty());
    // 4: a cylinder's side.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    int side = -1;
    for (int f = 0; f < c->m_F.Count(); ++f)
        if (!c->m_F[f].SurfaceOf()->IsPlanar(nullptr, 1e-6)) side = f;
    auto plane = patch(P(-20, -20, 20), P(20, -20, 20), P(20, 20, 20), P(-20, 20, 20));
    auto cy = dn::moveFacesToBoundary(*c, {side}, *plane, tol);
    CHECK(!cy.brep && !cy.why.empty());
}

TEST(move_face_to_boundary_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    const auto id = doc.add(*box(2));
    const auto roof = doc.add(*patch(P(-2, -2, 5.2), P(12, -2, 10.8), P(12, 12, 10.8), P(-2, 12, 5.2)));
    const int top = faceAt(*ON_Brep::Cast(doc.find(id)->geometry.get()), 2);
    CHECK(run.start("MoveFace", "ToBoundary"));
    run.input(dn::Input::pickedFace(id, top, P(5, 5, 2)));
    run.input(dn::Input::enter());
    CHECK(run.active() && run.prompt().selectObjects);
    doc.select(roof);
    run.input(dn::Input::enter());
    CHECK(!run.active() && doc.objects().size() == 2);
    CHECK(near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 800));
    // 5: one undo.
    run.typed("Undo");
    CHECK(near(dn::meshVolume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 200));
}
