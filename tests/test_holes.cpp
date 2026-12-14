// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// RoundHole and MakeHole (docs/commands/holes.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Hole.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
int faceTowards(const ON_Brep& b, const ON_3dVector& n)
{
    int best = -1;
    double bestDot = -2;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_Plane pl;
        if (!b.m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-9)) continue;
        if (b.m_F[i].m_bRev) pl.Flip();
        if (pl.zaxis * n > bestDot) bestDot = pl.zaxis * n, best = i;
    }
    return best;
}
// Volume from a fine display mesh.
double volume(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.001;
    s.maxAngle = 3;
    const dn::DisplayMesh m = dn::meshBrep(b, s);
    double v = 0;
    auto tri = [&](int i, int j, int k) {
        v += ON_3dVector(m.vertices[size_t(i)]) * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)]), ON_3dVector(m.vertices[size_t(k)])) / 6;
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return std::abs(v);
}
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b); }
const double tol = 0.001;
}  // namespace

TEST(round_hole)
{
    auto plate = box(20, 20, 5);
    const ON_3dVector down(0, 0, -1);
    // 1: through, diameter 6.
    auto r = dn::roundHole(*plate, P(10, 10, 5), down, 6, 0, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 2000 - ON_PI * 9 * 5));
    // 2: 3 deep; the bottom face stays whole (no hole through it).
    auto blind = dn::roundHole(*plate, P(10, 10, 5), down, 6, 3, tol);
    CHECK(blind.brep && blind.brep->IsSolid() && near(volume(*blind.brep), 2000 - ON_PI * 9 * 3));
    if (blind.brep) {
        const int bottom = faceTowards(*blind.brep, -ON_3dVector::ZAxis);
        CHECK(bottom >= 0 && blind.brep->m_F[bottom].LoopCount() == 1);
    }
    // The inward direction of the top face at a point.
    const ON_3dVector in = dn::inwardAt(*plate, faceTowards(*plate, ON_3dVector::ZAxis), P(10, 10, 5));
    CHECK(std::abs(in.z + 1) < 1e-9);
    // 4: a plate turned 30 degrees about x: the hole square to it, the same volume.
    ON_Xform rot;
    rot.Rotation(ON_PI / 6, ON_3dVector::XAxis, ON_3dPoint::Origin);
    ON_Brep tilted(*plate);
    tilted.Transform(rot);
    ON_3dPoint at = P(10, 10, 5);
    at.Transform(rot);
    const int top = faceTowards(tilted, rot * ON_3dVector::ZAxis);
    auto t = dn::roundHole(tilted, at, dn::inwardAt(tilted, top, at), 6, 0, tol);
    CHECK(t.brep && t.brep->IsSolid() && near(volume(*t.brep), 2000 - ON_PI * 9 * 5));
    // 5: outside the solid: refused.
    auto miss = dn::roundHole(*plate, P(40, 40, 5), down, 6, 0, tol);
    CHECK(!miss.brep && !miss.why.empty());
    // 6: through a cylinder's side, diameter 2: still one closed solid, a little lighter.
    ON_Cylinder cyl(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 5), 20);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    int side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i)
        if (!c->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-6)) side = i;
    const ON_3dVector cin = dn::inwardAt(*c, side, P(5, 0, 10));
    CHECK(std::abs(cin.x + 1) < 1e-6);
    auto ch = dn::roundHole(*c, P(5, 0, 10), cin, 2, 0, tol);
    CHECK(ch.brep && ch.brep->IsSolid() && volume(*ch.brep) < volume(*c) - ON_PI * 1 * 8);
}

TEST(make_hole)
{
    auto plate = box(20, 20, 5);
    // 7: a 5 x 5 square above the plate, through: 2000 - 125.
    ON_Polyline sq;
    for (auto p : {P(5, 5, 8), P(10, 5, 8), P(10, 10, 8), P(5, 10, 8), P(5, 5, 8)}) sq.Append(p);
    ON_PolylineCurve square(sq);
    const ON_3dVector dir = dn::holeDirection(*plate, square, tol);
    CHECK(std::abs(dir.z + 1) < 1e-9);
    auto r = dn::cutHole(*plate, square, dir, 0, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 1875));
    // Blind, 2 deep from where it meets the plate (not from the curve): 2000 - 50.
    auto blind = dn::cutHole(*plate, square, dir, 2, tol);
    CHECK(blind.brep && blind.brep->IsSolid() && near(volume(*blind.brep), 1950));
    // 8: an open curve: refused.
    ON_LineCurve open(P(5, 5, 8), P(10, 5, 8));
    CHECK(!dn::cutHole(*plate, open, ON_3dVector(0, 0, -1), 0, tol).brep);
}

TEST(hole_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto plate = box(20, 20, 5);
    const auto id = doc.add(*plate);
    const int top = faceTowards(*plate, ON_3dVector::ZAxis);
    // 3: two holes, then one undo takes away only the second.
    run.typed("RoundHole");
    CHECK(run.active() && run.prompt().faceUnderCursor);
    run.typed("Diameter");
    run.typed("4");
    run.input(dn::Input::pickedFace(id, top, P(5, 5, 5)));
    const double one = volume(*ON_Brep::Cast(doc.find(id)->geometry.get()));
    CHECK(near(one, 2000 - ON_PI * 4 * 5));
    const int afterOne = faceTowards(*ON_Brep::Cast(doc.find(id)->geometry.get()), ON_3dVector::ZAxis);
    run.input(dn::Input::pickedFace(id, afterOne, P(15, 15, 5)));
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000 - 2 * ON_PI * 4 * 5));
    run.typed("");
    CHECK(!run.active());
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), one));
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000));
    // MakeHole: the curve selected, Enter, a face of the plate; one undo.
    ON_Polyline sq;
    for (auto p : {P(5, 5, 8), P(10, 5, 8), P(10, 10, 8), P(5, 10, 8), P(5, 5, 8)}) sq.Append(p);
    const auto curve = doc.add(ON_PolylineCurve(sq));
    run.typed("MakeHole");
    doc.select(curve);
    run.typed("");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, faceTowards(*ON_Brep::Cast(doc.find(id)->geometry.get()), ON_3dVector::ZAxis), P(15, 15, 5)));
    CHECK(!run.active() && near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 1875));
    CHECK(doc.find(curve) != nullptr);  // the curve stays
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000));
}

TEST(round_hole_scripted_one_undo)
{
    // Card 39M2c: driven by an AI client or a script, the holes of one run are one undo step.
    dn::Document doc;
    dn::CommandRunner run{doc};
    run.setScriptedCheck([] { return true; });
    auto plate = box(20, 20, 5);
    const auto id = doc.add(*plate);
    run.typed("RoundHole");
    run.typed("Diameter=4");
    run.input(dn::Input::pickedFace(id, faceTowards(*plate, ON_3dVector::ZAxis), P(5, 5, 5)));
    run.input(dn::Input::pickedFace(id, faceTowards(*ON_Brep::Cast(doc.find(id)->geometry.get()), ON_3dVector::ZAxis), P(15, 15, 5)));
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000 - 2 * ON_PI * 4 * 5));
    run.typed("");
    CHECK(!run.active());
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000));
}

TEST(hole_grid_and_ellipse)
{
    // Nine holes one after another (every third 2 deep), then an elliptic hole over the middle one.
    auto cur = box(20, 20, 5);
    int ok = 0, n = 0;
    for (double x : {4.0, 10.0, 16.0})
        for (double y : {4.0, 10.0, 16.0}) {
            ++n;
            auto r = dn::roundHole(*cur, P(x, y, 5), ON_3dVector(0, 0, -1), 3, (n % 3 == 0) ? 2 : 0, tol);
            if (r.brep) cur = std::move(r.brep), ++ok;
        }
    CHECK(ok == 9 && cur->IsSolid() && near(volume(*cur), 2000 - ON_PI * 2.25 * (6 * 5 + 3 * 2)));
    ON_Ellipse el(ON_Plane(P(10, 10, 5), ON_3dVector::ZAxis), 3, 1.5);
    ON_NurbsCurve ec;
    el.GetNurbForm(ec);
    auto e = dn::cutHole(*cur, ec, ON_3dVector(0, 0, -1), 0, tol);
    CHECK(e.brep && e.brep->IsSolid());
}

TEST(place_hole)
{
    auto plate = box(20, 20, 5);
    const int top = faceTowards(*plate, ON_3dVector::ZAxis), side = faceTowards(*plate, ON_3dVector::XAxis);
    // 1: a 4 x 2 outline drawn elsewhere, placed on the top at (10,10), through.
    ON_Polyline rect;
    for (auto p : {P(28, 29), P(32, 29), P(32, 31), P(28, 31), P(28, 29)}) rect.Append(p);
    ON_PolylineCurve outline(rect);
    const ON_Plane at = dn::holeFrame(*plate, top, P(10, 10, 5), ON_xy_plane);
    auto r = dn::placeHole(*plate, outline, P(30, 30), at, 0, 0, ON_xy_plane, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 1960));
    auto holeBox = [](const ON_Brep& b) {
        ON_BoundingBox bb;
        for (int li = 0; li < b.m_L.Count(); ++li)
            if (b.m_L[li].m_type == ON_BrepLoop::inner)
                for (int t = 0; t < b.m_L[li].TrimCount(); ++t) bb.Union(b.m_L[li].Trim(t)->Edge()->BoundingBox());
        return bb;
    };
    if (r.brep) {
        const ON_BoundingBox bb = holeBox(*r.brep);
        CHECK(std::abs(bb.Center().x - 10) < 1e-6 && std::abs(bb.Center().y - 10) < 1e-6 && std::abs(bb.m_max.x - bb.m_min.x - 4) < 1e-6);
    }
    // 2: turned 90 degrees: 2 x 4.
    auto turned = dn::placeHole(*plate, outline, P(30, 30), at, ON_PI / 2, 0, ON_xy_plane, tol);
    CHECK(turned.brep && near(volume(*turned.brep), 1960));
    if (turned.brep) {
        const ON_BoundingBox bb = holeBox(*turned.brep);
        CHECK(std::abs(bb.m_max.x - bb.m_min.x - 2) < 1e-6 && std::abs(bb.m_max.y - bb.m_min.y - 4) < 1e-6);
    }
    // 3: on the x = 20 side: in along -x, right through (20 long).
    auto onSide = dn::placeHole(*plate, outline, P(30, 30), dn::holeFrame(*plate, side, P(20, 10, 2.5), ON_xy_plane), 0, 0,
                                ON_xy_plane, tol);
    CHECK(onSide.brep && onSide.brep->IsSolid() && near(volume(*onSide.brep), 2000 - 8 * 20));
    // 7: placed off the solid: refused.
    ON_Plane away = at;
    away.origin = P(40, 40, 5);
    away.UpdateEquation();
    CHECK(!dn::placeHole(*plate, outline, P(30, 30), away, 0, 0, ON_xy_plane, tol).brep);
}

TEST(revolved_hole)
{
    auto plate = box(20, 20, 5);
    const int top = faceTowards(*plate, ON_3dVector::ZAxis);
    const ON_Plane at = dn::holeFrame(*plate, top, P(10, 10, 5), ON_xy_plane);
    const ON_Line axis(P(0, 0, 0), P(0, 0, -1));
    // 5: a stepped hole: radius 3 for 1, then radius 1.5 down to 4.
    ON_Polyline step;
    for (auto p : {P(3, 0, 0), P(3, 0, -1), P(1.5, 0, -1), P(1.5, 0, -4)}) step.Append(p);
    auto r = dn::revolvedHole(*plate, ON_PolylineCurve(step), axis, at, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 2000 - ON_PI * 9 - ON_PI * 2.25 * 3));
    // 6: countersunk, right through: a cone 3 -> 1.5 over 1.5, then radius 1.5 on through.
    ON_Polyline sink;
    for (auto p : {P(3, 0, 0), P(1.5, 0, -1.5), P(1.5, 0, -6)}) sink.Append(p);
    auto c = dn::revolvedHole(*plate, ON_PolylineCurve(sink), axis, at, tol);
    const double cone = ON_PI / 3 * 1.5 * (9 + 2.25 + 4.5), rest = ON_PI * 2.25 * 3.5;
    CHECK(c.brep && c.brep->IsSolid() && near(volume(*c.brep), 2000 - cone - rest));
    // 7: off the solid.
    ON_Plane away = at;
    away.origin = P(40, 40, 5);
    away.UpdateEquation();
    CHECK(!dn::revolvedHole(*plate, ON_PolylineCurve(step), axis, away, tol).brep);
    // 8: a section out of the centre line's plane: refused.
    ON_Polyline skew;
    for (auto p : {P(3, 0, 0), P(3, 1, -1), P(1.5, 2, -4)}) skew.Append(p);
    auto bad = dn::revolvedHole(*plate, ON_PolylineCurve(skew), axis, at, tol);
    CHECK(!bad.brep && !bad.why.empty());
}

TEST(place_and_revolved_hole_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto plate = box(20, 20, 5);
    const auto id = doc.add(*plate);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    auto topOf = [&] { return faceTowards(*cur(), ON_3dVector::ZAxis); };
    ON_Polyline rect;
    for (auto p : {P(28, 29), P(32, 29), P(32, 31), P(28, 31), P(28, 29)}) rect.Append(p);
    const auto outline = doc.add(ON_PolylineCurve(rect));
    // 4: PlaceHole twice (base point by Enter: the middle), then one undo takes one away.
    run.typed("PlaceHole");
    CHECK(run.active() && run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(outline, P(28, 30)));
    CHECK(doc.selected().size() == 1 && doc.selected()[0] == outline);  // the picked curve is lit up
    run.typed("");
    CHECK(run.active() && run.prompt().faceUnderCursor);
    run.input(dn::Input::pickedFace(id, topOf(), P(6, 6, 5)));
    run.input(dn::Input::pickedFace(id, topOf(), P(14, 14, 5)));
    run.typed("");
    CHECK(!run.active() && near(volume(*cur()), 2000 - 2 * 40));
    CHECK(doc.selected().empty());  // and let go of when the command ends
    run.typed("Undo");
    CHECK(near(volume(*cur()), 1960));
    run.typed("Undo");
    CHECK(near(volume(*cur()), 2000));
    // RevolvedHole: a stepped section, centre line by two points, put down on the top.
    ON_Polyline step;
    for (auto p : {P(43, 0, 0), P(43, 0, -1), P(41.5, 0, -1), P(41.5, 0, -4)}) step.Append(p);
    const auto section = doc.add(ON_PolylineCurve(step));
    run.typed("RevolvedHole");
    run.input(dn::Input::pickedCurve(section, P(43, 0, -0.5)));
    run.typed("40,0,0");
    run.typed("40,0,-1");
    run.input(dn::Input::pickedFace(id, topOf(), P(10, 10, 5)));
    run.typed("");
    CHECK(!run.active() && near(volume(*cur()), 2000 - ON_PI * 9 - ON_PI * 2.25 * 3));
}
