// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveFace on solids with curved faces through OCCT (batch 19, docs/commands/move_face.md 第 7 节). Built only with OCCT
// (dnurbs_occt_tests): OCCT's face offsetting installed as the app does.
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Measure.h"
#include "core/MoveFace.h"
#include "occt/OcctMoveFace.h"
#include "occt/occt_shapes.h"
#include "testing.h"

using namespace occt_shapes;

namespace {
double vol(const ON_Brep& b) { return dn::brepVolume(b).value; }
bool near(double a, double b, double rel) { return std::abs(a - b) <= rel * std::abs(b); }
// The face whose outward normal at its middle is nearest `dir`.
int faceFacing(const ON_Brep& b, const ON_3dVector& dir)
{
    int best = -1;
    double most = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = dn::outwardNormal(b, i) * dir;
        if (d > most) most = d, best = i;
    }
    return best;
}
}  // namespace

TEST(move_face_curved_cylinder_top_up)
{
    dn::occt::installFaceOffsetting();
    auto c = cylinder(ON_xy_plane, 5, 10);
    CHECK(near(vol(*c), ON_PI * 25 * 10, 1e-6));
    const int top = faceFacing(*c, ON_3dVector::ZAxis);
    dn::MoveFacesResult r = dn::moveFaces(*c, {top}, ON_3dVector(0, 0, 3), true, kTol);
    CHECK(r.brep != nullptr);
    if (r.brep) {
        CHECK(r.brep->IsSolid());
        CHECK(near(vol(*r.brep), ON_PI * 25 * 13, 1e-4));
    }
}

TEST(move_face_curved_cylinder_side_out_and_in)
{
    dn::occt::installFaceOffsetting();
    auto c = cylinder(ON_xy_plane, 5, 10);
    int side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i) {
        ON_Plane pl;
        if (!c->m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-6)) side = i;
    }
    CHECK(side >= 0);
    // Along the normal a sideways move counts by its part along the face's normal at its middle: typed as a distance.
    const ON_3dVector n = dn::outwardNormal(*c, side);
    dn::MoveFacesResult out = dn::moveFaces(*c, {side}, 2 * n, true, kTol);
    CHECK(out.brep != nullptr);
    if (out.brep) CHECK(near(vol(*out.brep), ON_PI * 49 * 10, 1e-4));
    dn::MoveFacesResult in = dn::moveFaces(*c, {side}, -1 * n, true, kTol);
    CHECK(in.brep != nullptr);
    if (in.brep) CHECK(near(vol(*in.brep), ON_PI * 16 * 10, 1e-4));
}

TEST(move_face_curved_free_refused_and_too_far)
{
    dn::occt::installFaceOffsetting();
    auto c = cylinder(ON_xy_plane, 5, 10);
    const int top = faceFacing(*c, ON_3dVector::ZAxis);
    dn::MoveFacesResult f = dn::moveFaces(*c, {top}, ON_3dVector(1, 0, 3), false, kTol);
    CHECK(!f.brep);
    CHECK(f.why.find("Normal") != std::string::npos);
    dn::MoveFacesResult far = dn::moveFaces(*c, {top}, ON_3dVector(0, 0, -12), true, kTol);
    CHECK(!far.brep);
    CHECK(!far.why.empty());
}

TEST(move_face_curved_command)
{
    dn::occt::installFaceOffsetting();
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto c = cylinder(ON_xy_plane, 5, 10);
    const int top = faceFacing(*c, ON_3dVector::ZAxis);
    const dn::ObjectId id = doc.add(*c);
    run.typed("MoveFace");
    run.input(dn::Input::pickedFace(id, top, ON_3dPoint(0, 0, 10)));
    run.typed("");
    run.typed("0,0,10");
    run.typed("4");  // a distance along the face's normal
    CHECK(!run.active());
    const auto* b = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(b && b->IsSolid());
    if (b) CHECK(near(vol(*b), ON_PI * 25 * 14, 1e-4));
}
