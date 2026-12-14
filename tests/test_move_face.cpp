// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveFace (docs/commands/move_face.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/MoveFace.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// The face whose outward normal is nearest `n`.
int faceTowards(const ON_Brep& b, const ON_3dVector& n)
{
    int best = -1;
    double bestDot = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-9);
        if (b.m_F[i].m_bRev) pl.Flip();
        if (pl.zaxis * n > bestDot) bestDot = pl.zaxis * n, best = i;
    }
    return best;
}
double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
}  // namespace

TEST(move_face_box)
{
    auto b = box(10, 10, 10);
    // 1: the top up 5: 10 x 10 x 15, still a closed solid of six faces.
    auto r = dn::moveFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, ON_3dVector(0, 0, 5), true, 0.001);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6);
    if (r.brep) {
        const ON_BoundingBox bb = r.brep->BoundingBox();
        CHECK(std::abs(bb.m_max.z - 15) < 1e-9 && std::abs(volume(*r.brep) - 1500) < 1e-6);  // 7: volume
    }
    // 2: a side in by 3 (along its normal: a move of -3 along +x for the +x face).
    auto s = dn::moveFaces(*b, {faceTowards(*b, ON_3dVector::XAxis)}, ON_3dVector(-3, 0, 0), true, 0.001);
    CHECK(s.brep && std::abs(s.brep->BoundingBox().m_max.x - 7) < 1e-9 && std::abs(volume(*s.brep) - 700) < 1e-6);
    // Along the normal only: a move with a sideways part moves the top up by its upward part alone.
    auto n = dn::moveFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, ON_3dVector(3, 0, 5), true, 0.001);
    CHECK(n.brep && std::abs(volume(*n.brep) - 1500) < 1e-6 && std::abs(n.brep->BoundingBox().m_max.x - 10) < 1e-9);
    // 4: Free: the top moved (3, 0, 5): the sides lean, still closed; the volume of the slanted box is the same as an
    // upright one 15 high.
    auto f = dn::moveFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, ON_3dVector(3, 0, 5), false, 0.001);
    CHECK(f.brep && f.brep->IsSolid());
    CHECK(f.brep && std::abs(f.brep->BoundingBox().m_max.x - 13) < 1e-9 && std::abs(volume(*f.brep) - 1500) < 1e-6);
    // 5: down 12 (more than its height): refused.
    auto t = dn::moveFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, ON_3dVector(0, 0, -12), true, 0.001);
    CHECK(!t.brep && !t.why.empty());
    // 6: a cylinder: not this time.
    ON_Cylinder cyl(ON_Circle(P(0, 0), 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    auto cr = dn::moveFaces(*c, {0}, ON_3dVector(0, 0, 5), true, 0.001);
    CHECK(!cr.brep && cr.why.find("plane") != std::string::npos);
}

TEST(move_face_l_shape)
{
    // 3: an L extruded 10 high: its top up 4 (one face here); and its two inner walls moved together.
    ON_Polyline l;
    for (const auto& p : {P(0, 0), P(20, 0), P(20, 5), P(5, 5), P(5, 15), P(0, 15), P(0, 0)}) l.Append(p);
    const ON_PolylineCurve outline(l);
    std::string why;
    auto solid = dn::extrudeCurve(outline, ON_3dVector(0, 0, 10), true, 0.001, why);
    CHECK(solid && solid->IsSolid());
    if (!solid) return;
    const double v0 = volume(*solid);  // 175 x 10
    auto up = dn::moveFaces(*solid, {faceTowards(*solid, ON_3dVector::ZAxis)}, ON_3dVector(0, 0, 4), true, 0.001);
    CHECK(up.brep && up.brep->IsSolid() && std::abs(volume(*up.brep) - v0 * 1.4) < 1e-6);
    // The two end faces (x = 20 and y = 15) out by 2 each, together.
    int endX = -1, endY = -1;
    for (int i = 0; i < solid->m_F.Count(); ++i) {
        const ON_3dPoint c = solid->m_F[i].BoundingBox().Center();
        if (std::abs(c.x - 20) < 1e-9) endX = i;
        if (std::abs(c.y - 15) < 1e-9) endY = i;
    }
    auto both = dn::moveFaces(*solid, {endX, endY}, ON_3dVector(2, 2, 0), true, 0.001);
    CHECK(both.brep && both.brep->IsSolid() && std::abs(volume(*both.brep) - (v0 + 2 * 5 * 10 + 2 * 5 * 10)) < 1e-6);
    // Free, and a face next to it could not stay flat: the end face lifted 3 would bend the L-shaped bottom. Refused.
    auto bend = dn::moveFaces(*solid, {endX}, ON_3dVector(0, 0, 3), false, 0.001);
    CHECK(!bend.brep && bend.why.find("bend") != std::string::npos);
}

TEST(move_face_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    run.typed("MoveFace");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, faceTowards(*b, ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("");  // done picking faces
    run.typed("5,5,10");
    run.typed("5,5,15");
    CHECK(!run.active());
    const auto* got = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(got && got->IsSolid() && std::abs(got->BoundingBox().m_max.z - 15) < 1e-9);
    // 8: one undo.
    run.typed("Undo");
    CHECK(std::abs(doc.find(id)->geometry->BoundingBox().m_max.z - 10) < 1e-9);
}

TEST(shell_box)
{
    auto b = box(10, 10, 10);
    const int top = faceTowards(*b, ON_3dVector::ZAxis), side = faceTowards(*b, ON_3dVector::XAxis);
    // 1, 2: the top opened, walls 1 thick: the outside the same, the inside 8 x 8 x 9; volume 1000 - 576 = 424.
    auto r = dn::shellSolid(*b, {top}, 1, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    if (r.brep) {
        const ON_BoundingBox bb = r.brep->BoundingBox();
        CHECK(std::abs(bb.m_max.z - 10) < 1e-9 && std::abs(bb.m_max.x - 10) < 1e-9);
        CHECK(std::abs(volume(*r.brep) - 424) < 1e-6);
        CHECK(r.brep->m_F.Count() == 11);  // 5 outside, 5 inside, the rim
    }
    // 3: the top and a side opened.
    auto two = dn::shellSolid(*b, {top, side}, 1, 0.001);
    CHECK(two.brep && two.brep->IsSolid() && std::abs(volume(*two.brep) - (1000 - 9 * 8 * 9)) < 1e-6);
    // Three meeting at a corner (top, +x, +y): the inside 9 x 9 x 9; and opposite sides (+x, -x): a tube.
    const int back = faceTowards(*b, ON_3dVector::YAxis), left = faceTowards(*b, -ON_3dVector::XAxis);
    auto three = dn::shellSolid(*b, {top, side, back}, 1, 0.001);
    CHECK(three.brep && three.brep->IsSolid() && std::abs(volume(*three.brep) - (1000 - 729)) < 1e-6);
    auto tube = dn::shellSolid(*b, {side, left}, 1, 0.001);
    CHECK(tube.brep && tube.brep->IsSolid() && std::abs(volume(*tube.brep) - (1000 - 10 * 8 * 8)) < 1e-6);
    // 5: no openings: a sealed hollow, 1000 - 512 = 488.
    auto sealed = dn::shellSolid(*b, {}, 1, 0.001);
    CHECK(sealed.brep && sealed.brep->IsSolid() && std::abs(volume(*sealed.brep) - 488) < 1e-6);
    // 6: walls 6 thick in a box of 10: refused.
    auto thick = dn::shellSolid(*b, {top}, 6, 0.001);
    CHECK(!thick.brep && thick.why.find("too thick") != std::string::npos);
    // 7: a cylinder's curved side cannot be an opening (curved solids: docs/commands/shell_curved.md).
    ON_Cylinder cyl(ON_Circle(P(0, 0), 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    CHECK(!dn::shellSolid(*c, {0}, 1, 0.001).brep);
}

TEST(shell_l_and_command)
{
    // 4: an L 10 high, its top opened, walls 0.5.
    ON_Polyline l;
    for (const auto& p : {P(0, 0), P(20, 0), P(20, 5), P(5, 5), P(5, 15), P(0, 15), P(0, 0)}) l.Append(p);
    const ON_PolylineCurve outline(l);
    std::string why;
    auto solid = dn::extrudeCurve(outline, ON_3dVector(0, 0, 10), true, 0.001, why);
    CHECK(solid != nullptr);
    if (!solid) return;
    auto r = dn::shellSolid(*solid, {faceTowards(*solid, ON_3dVector::ZAxis)}, 0.5, 0.001);
    CHECK(r.brep && r.brep->IsSolid());
    // Inside: the L moved in 0.5 all round (19.5 x 4 + 4 x 10 ... as an L: (0.5..19.5 x 0.5..4.5) + (0.5..4.5 x 4.5..14.5)),
    // 9.5 deep.
    const double insideArea = 19 * 4 + 4 * 10;
    if (r.brep) CHECK(std::abs(volume(*r.brep) - (150 * 10 - insideArea * 9.5)) < 1e-6);  // the L is 20 x 5 + 5 x 10
    // By command: the top clicked, the thickness typed, Enter; one undo.
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    run.typed("Shell");
    run.typed("Thickness");
    run.typed("2");
    run.input(dn::Input::pickedFace(id, faceTowards(*b, ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("");
    const auto* got = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(!run.active() && got && got->IsSolid() && std::abs(volume(*got) - (1000 - 6 * 6 * 8)) < 1e-6);
    run.typed("Undo");
    CHECK(std::abs(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())) - 1000) < 1e-6);
    // A sealed hollow from a selected solid with no face clicked.
    doc.setSelection({id});
    run.typed("Shell");
    run.typed("");
    got = ON_Brep::Cast(doc.find(id)->geometry.get());
    CHECK(got && std::abs(volume(*got) - (1000 - 6 * 6 * 6)) < 1e-6);
}
