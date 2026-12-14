// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// MoveHole, CopyHole, RotateHole, ArrayHole, ArrayHolePolar (docs/commands/hole_edit.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/Hole.h"
#include "core/HoleEdit.h"
#include "core/Meshing.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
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
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
// The hole edge passing nearest p.
int edgeNear(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < b.m_E.Count(); ++i) {
        bool hole = false;
        for (int k = 0; k < b.m_E[i].TrimCount(); ++k)
            hole = hole || b.m_E[i].Trim(k)->Loop()->m_type == ON_BrepLoop::inner;
        if (!hole) continue;
        const double d = b.m_E[i].PointAt(dn::closestParameter(b.m_E[i], p)).DistanceTo(p);
        if (d < bd) bd = d, best = i;
    }
    return best;
}
// Holes (inner loops on the top face, z = 5): their centres.
std::vector<ON_3dPoint> topHoles(const ON_Brep& b)
{
    std::vector<ON_3dPoint> out;
    for (int li = 0; li < b.m_L.Count(); ++li) {
        const ON_BrepLoop& L = b.m_L[li];
        if (L.m_type != ON_BrepLoop::inner) continue;
        ON_BoundingBox bb;
        for (int t = 0; t < L.TrimCount(); ++t) {
            const ON_BrepEdge* e = L.Trim(t)->Edge();
            for (int k = 0; k <= 64; ++k) bb.Set(e->PointAt(e->Domain().ParameterAt(k / 64.0)), true);
        }
        if (std::abs(bb.m_max.z - 5) < 1e-6 && std::abs(bb.m_min.z - 5) < 1e-6) out.push_back(bb.Center());
    }
    return out;
}
bool hasHoleAt(const ON_Brep& b, const ON_3dPoint& c)
{
    for (const auto& h : topHoles(b))
        if (h.DistanceTo(c) < 5e-3) return true;
    return false;
}
ON_Xform move(const ON_3dVector& v)
{
    return ON_Xform::TranslationTransformation(v);
}
}  // namespace

TEST(hole_move_and_copy)
{
    auto plate = box(20, 20, 5);
    const ON_3dVector down(0, 0, -1);
    auto holed = std::move(dn::roundHole(*plate, P(5, 5, 5), down, 4, 0, tol).brep);
    std::string why;
    auto h = dn::holeAt(*holed, edgeNear(*holed, P(7, 5, 5)), tol, why);
    CHECK(h && h->depth == 0 && std::abs(h->dir.z + 1) < 1e-9);
    if (!h) return;
    // 1: moved by (10,0): the hole at (15,5), (5,5) filled, the volume the same, closed.
    auto r = dn::placeHoles(*holed, {*h}, {move(ON_3dVector(10, 0, 0))}, false, tol);
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 2000 - ON_PI * 4 * 5));
    CHECK(r.brep && hasHoleAt(*r.brep, P(15, 5, 5)) && !hasHoleAt(*r.brep, P(5, 5, 5)));
    // 2: a blind hole 2 deep moves as a blind hole 2 deep.
    auto blind = std::move(dn::roundHole(*plate, P(5, 5, 5), down, 4, 2, tol).brep);
    auto hb = dn::holeAt(*blind, edgeNear(*blind, P(7, 5, 5)), tol, why);
    CHECK(hb && std::abs(hb->depth - 2) < 1e-6);
    if (hb) {
        auto rb = dn::placeHoles(*blind, {*hb}, {move(ON_3dVector(10, 0, 0))}, false, tol);
        CHECK(rb.brep && rb.brep->IsSolid() && near(volume(*rb.brep), 2000 - ON_PI * 4 * 2) && hasHoleAt(*rb.brep, P(15, 5, 5)));
    }
    // 3: copied: two holes.
    auto c = dn::placeHoles(*holed, {*h}, {move(ON_3dVector(10, 0, 0))}, true, tol);
    CHECK(c.brep && c.brep->IsSolid() && near(volume(*c.brep), 2000 - 2 * ON_PI * 4 * 5));
    // 7: moved off the solid: refused.
    auto off = dn::placeHoles(*holed, {*h}, {move(ON_3dVector(40, 0, 0))}, false, tol);
    CHECK(!off.brep && !off.why.empty());
}

TEST(hole_rotate_and_arrays)
{
    auto plate = box(20, 20, 5);
    const ON_3dVector down(0, 0, -1);
    std::string why;
    // 4: a 4 x 2 square hole turned 90 degrees about its centre: 2 x 4.
    ON_Polyline sq;
    for (auto p : {P(8, 9, 5), P(12, 9, 5), P(12, 11, 5), P(8, 11, 5), P(8, 9, 5)}) sq.Append(p);
    auto rect = std::move(dn::cutHole(*plate, ON_PolylineCurve(sq), down, 0, tol).brep);
    auto h = dn::holeAt(*rect, edgeNear(*rect, P(10, 9, 5)), tol, why);
    CHECK(h.has_value());
    if (h) {
        ON_Xform rot;
        rot.Rotation(ON_PI / 2, h->plane.zaxis, h->centre);
        auto r = dn::placeHoles(*rect, {*h}, {rot}, false, tol);
        CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 2000 - 8 * 5));
        if (r.brep) {
            ON_BoundingBox bb;
            for (int li = 0; li < r.brep->m_L.Count(); ++li)
                if (r.brep->m_L[li].m_type == ON_BrepLoop::inner)
                    for (int t = 0; t < r.brep->m_L[li].TrimCount(); ++t) bb.Union(r.brep->m_L[li].Trim(t)->Edge()->BoundingBox());
            CHECK(std::abs(bb.m_max.x - bb.m_min.x - 2) < 1e-6 && std::abs(bb.m_max.y - bb.m_min.y - 4) < 1e-6);
        }
    }
    // 5: a 3 x 2 array, 5 apart, from a hole at (5,5): six holes.
    auto one = std::move(dn::roundHole(*plate, P(5, 5, 5), down, 2, 0, tol).brep);
    auto ho = dn::holeAt(*one, edgeNear(*one, P(6, 5, 5)), tol, why);
    CHECK(ho.has_value());
    if (ho) {
        std::vector<ON_Xform> grid;
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 3; ++i)
                if (i || j) grid.push_back(move(ON_3dVector(5.0 * i, 5.0 * j, 0)));
        auto a = dn::placeHoles(*one, {*ho}, grid, true, tol);
        CHECK(a.brep && a.made == 5 && a.brep->IsSolid() && topHoles(*a.brep).size() == 6);
        CHECK(a.brep && hasHoleAt(*a.brep, P(15, 10, 5)) && hasHoleAt(*a.brep, P(10, 5, 5)));
    }
    // 6: polar, about (10,10) from a hole at (15,10), four in all.
    auto start = std::move(dn::roundHole(*plate, P(15, 10, 5), down, 2, 0, tol).brep);
    auto hp = dn::holeAt(*start, edgeNear(*start, P(16, 10, 5)), tol, why);
    CHECK(hp.has_value());
    if (hp) {
        std::vector<ON_Xform> turns;
        for (int k = 1; k < 4; ++k) {
            ON_Xform x;
            x.Rotation(k * ON_PI / 2, ON_3dVector::ZAxis, P(10, 10, 5));
            turns.push_back(x);
        }
        auto p = dn::placeHoles(*start, {*hp}, turns, true, tol);
        CHECK(p.brep && p.brep->IsSolid() && topHoles(*p.brep).size() == 4);
        CHECK(p.brep && hasHoleAt(*p.brep, P(10, 15, 5)) && hasHoleAt(*p.brep, P(5, 10, 5)) && hasHoleAt(*p.brep, P(10, 5, 5)));
    }
    // 8: a hole in a cylinder's side: not this time.
    ON_Cylinder cyl(ON_Circle(ON_Plane(P(0, 0, 0), ON_3dVector::ZAxis), 5), 20);
    std::unique_ptr<ON_Brep> cb(ON_BrepCylinder(cyl, true, true));
    int side = -1;
    for (int i = 0; i < cb->m_F.Count(); ++i)
        if (!cb->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-6)) side = i;
    auto ch = dn::roundHole(*cb, P(5, 0, 10), ON_3dVector(-1, 0, 0), 2, 0, tol);
    CHECK(ch.brep != nullptr);
    if (ch.brep) {
        why.clear();
        CHECK(!dn::holeAt(*ch.brep, edgeNear(*ch.brep, P(5, 1, 10)), tol, why) && !why.empty());
    }
    (void)side;
}

TEST(hole_edit_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto plate = box(20, 20, 5);
    auto holed = std::move(dn::roundHole(*plate, P(5, 5, 5), ON_3dVector(0, 0, -1), 4, 0, tol).brep);
    const auto id = doc.add(*holed);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // MoveHole: the hole's edge, Enter, from (5,5,5) to (15,5,5).
    run.typed("MoveHole");
    CHECK(run.active() && run.prompt().pickEdges);
    run.input(dn::Input::pickedEdge(id, edgeNear(*cur(), P(7, 5, 5)), P(7, 5, 5)));
    run.typed("");
    run.typed("5,5,5");
    run.typed("15,5,5");
    CHECK(!run.active() && hasHoleAt(*cur(), P(15, 5, 5)) && !hasHoleAt(*cur(), P(5, 5, 5)));
    // 9: one undo.
    run.typed("Undo");
    CHECK(hasHoleAt(*cur(), P(5, 5, 5)) && !hasHoleAt(*cur(), P(15, 5, 5)));
    // ArrayHole: 3 x 1, 5 apart.
    run.typed("ArrayHole");
    run.input(dn::Input::pickedEdge(id, edgeNear(*cur(), P(7, 5, 5)), P(7, 5, 5)));
    run.typed("3");
    run.typed("1");
    run.typed("5");
    CHECK(!run.active() && topHoles(*cur()).size() == 3 && hasHoleAt(*cur(), P(15, 5, 5)));
    // ArrayHolePolar: about (10,10), 4 in all, Enter for 360.
    run.typed("Undo");
    run.typed("ArrayHolePolar");
    run.input(dn::Input::pickedEdge(id, edgeNear(*cur(), P(7, 5, 5)), P(7, 5, 5)));
    run.typed("10,10,5");
    run.typed("4");
    run.typed("");
    CHECK(!run.active() && topHoles(*cur()).size() == 4 && hasHoleAt(*cur(), P(15, 15, 5)));
    // CopyHole keeps the original; RotateHole with an angle.
    run.typed("Undo");
    run.typed("CopyHole");
    run.input(dn::Input::pickedEdge(id, edgeNear(*cur(), P(7, 5, 5)), P(7, 5, 5)));
    run.typed("");
    run.typed("0,0,0");
    run.typed("0,10,0");
    CHECK(!run.active() && hasHoleAt(*cur(), P(5, 5, 5)) && hasHoleAt(*cur(), P(5, 15, 5)));
    run.typed("Undo");
    run.typed("RotateHole");
    run.input(dn::Input::pickedEdge(id, edgeNear(*cur(), P(7, 5, 5)), P(7, 5, 5)));
    run.typed("");
    run.typed("10,10,5");
    run.typed("180");
    CHECK(!run.active() && hasHoleAt(*cur(), P(15, 15, 5)) && !hasHoleAt(*cur(), P(5, 5, 5)));
}
