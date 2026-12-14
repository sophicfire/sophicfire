// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Untrim and friends (docs/commands/untrim.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Hole.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/Untrim.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
// Area and volume from a fine display mesh.
dn::DisplayMesh fine(const ON_Brep& b)
{
    dn::MeshSettings s;
    s.maxDeviation = 0.001;
    s.maxAngle = 3;
    return dn::meshBrep(b, s);
}
double area(const ON_Brep& b)
{
    const dn::DisplayMesh m = fine(b);
    double a = 0;
    auto tri = [&](int i, int j, int k) {
        a += 0.5 * ON_CrossProduct(ON_3dVector(m.vertices[size_t(j)] - m.vertices[size_t(i)]),
                                   ON_3dVector(m.vertices[size_t(k)] - m.vertices[size_t(i)]))
                       .Length();
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return a;
}
double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
ON_PolylineCurve poly(std::initializer_list<ON_3dPoint> pts)
{
    ON_Polyline pl;
    for (auto p : pts) pl.Append(p);
    return ON_PolylineCurve(pl);
}
std::unique_ptr<ON_Brep> plateFace(const std::vector<const ON_Curve*>& curves)
{
    auto ps = dn::planarSurfaces(curves, ON_3dVector::ZAxis, tol);
    return ps.breps.size() == 1 ? std::move(ps.breps[0]) : nullptr;
}
std::unique_ptr<ON_Brep> box(double sx, double sy, double sz)
{
    ON_3dPoint c[8] = {P(0, 0, 0), P(sx, 0, 0), P(sx, sy, 0), P(0, sy, 0), P(0, 0, sz), P(sx, 0, sz), P(sx, sy, sz), P(0, sy, sz)};
    return std::unique_ptr<ON_Brep>(ON_BrepBox(c));
}
// An edge on an inner loop (of face `face`, or any face when -1).
int holeEdge(const ON_Brep& b, int face = -1)
{
    for (int li = 0; li < b.m_L.Count(); ++li)
        if (b.m_L[li].m_type == ON_BrepLoop::inner && (face < 0 || b.m_L[li].m_fi == face)) return b.m_L[li].Trim(0)->m_ei;
    return -1;
}
}  // namespace

TEST(untrim_plane)
{
    auto sq = poly({P(0, 0), P(10, 0), P(10, 10), P(0, 10), P(0, 0)});
    ON_ArcCurve circle(ON_Circle(ON_Plane(P(5, 5), ON_3dVector::ZAxis), 2));
    auto holed = plateFace({&sq, &circle});
    CHECK(holed && holed->m_F.Count() == 1 && dn::isTrimmed(holed->m_F[0]));
    if (!holed) return;
    // 1, 2: Untrim on the hole's edge: the whole square again; the circle can be kept.
    auto r = dn::untrimAtEdge(*holed, holeEdge(*holed), false, tol);
    CHECK(r.brep && r.brep->m_L.Count() == 1 && near(area(*r.brep), 100));
    CHECK(r.trims.size() == 1 && r.trims[0]->IsClosed());
    // 3: a corner cut off (a pentagon): Untrim on the cut edge gives the full surface back.
    auto pent = poly({P(0, 0), P(10, 0), P(10, 6), P(6, 10), P(0, 10), P(0, 0)});
    auto cut = plateFace({&pent});
    CHECK(cut && dn::isTrimmed(cut->m_F[0]) && near(area(*cut), 92));
    int cutEdge = -1;
    for (int i = 0; cut && i < cut->m_E.Count(); ++i) {
        const ON_3dPoint m = cut->m_E[i].PointAt(cut->m_E[i].Domain().Mid());
        if (std::abs(m.x - 8) < 1e-6 && std::abs(m.y - 8) < 1e-6) cutEdge = i;
    }
    auto whole = dn::untrimAtEdge(*cut, cutEdge, false, tol);
    CHECK(whole.brep && !dn::isTrimmed(whole.brep->m_F[0]) && near(area(*whole.brep), 100));
    // 7, 8: the cut square with a hole: UntrimBorder keeps the hole; UntrimAll takes both off.
    ON_ArcCurve small(ON_Circle(ON_Plane(P(3, 3), ON_3dVector::ZAxis), 1));
    auto both = plateFace({&pent, &small});
    CHECK(both != nullptr);
    if (both) {
        auto border = dn::untrimFace(*both, 0, true, tol);
        CHECK(border.brep && border.brep->m_L.Count() == 2 && near(area(*border.brep), 100 - ON_PI));
        auto all = dn::untrimFace(*both, 0, false, tol);
        CHECK(all.brep && all.brep->m_L.Count() == 1 && near(area(*all.brep), 100));
    }
    // 9: an untrimmed face: refused.
    auto plain = plateFace({&sq});
    CHECK(plain && !dn::isTrimmed(plain->m_F[0]));
    CHECK(!dn::untrimFace(*plain, 0, false, tol).brep);
    CHECK(!dn::untrimAtEdge(*plain, 0, false, tol).brep);
}

TEST(untrim_holes_in_solids)
{
    auto plate = box(20, 20, 5);
    const ON_3dVector down(0, 0, -1);
    // 4: a through hole: filled, its wall gone, 2000 again and closed.
    auto through = dn::roundHole(*plate, P(10, 10, 5), down, 6, 0, tol);
    CHECK(through.brep);
    if (!through.brep) return;
    auto r = dn::untrimAtEdge(*through.brep, holeEdge(*through.brep), true, tol);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 6 && near(volume(*r.brep), 2000));
    // 5: a blind hole.
    auto blind = dn::roundHole(*plate, P(10, 10, 5), down, 6, 2, tol);
    auto rb = dn::untrimAtEdge(*blind.brep, holeEdge(*blind.brep), true, tol);
    CHECK(rb.brep && rb.brep->IsSolid() && rb.brep->m_F.Count() == 6 && near(volume(*rb.brep), 2000));
    // 6: three holes: all filled.
    auto cur = std::make_unique<ON_Brep>(*plate);
    for (double x : {4.0, 10.0, 16.0}) cur = std::move(dn::roundHole(*cur, P(x, 10, 5), down, 3, x == 10 ? 2 : 0, tol).brep);
    auto all = dn::untrimAllHoles(*cur, tol);
    CHECK(all.brep && all.brep->IsSolid() && all.filled == 3 && all.brep->m_F.Count() == 6 && near(volume(*all.brep), 2000));
    // A box edge is not a hole.
    CHECK(!dn::untrimAtEdge(*plate, 0, true, tol).brep);
}

TEST(untrim_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto plate = box(20, 20, 5);
    auto holed = dn::roundHole(*plate, P(10, 10, 5), ON_3dVector(0, 0, -1), 6, 0, tol);
    const auto id = doc.add(*holed.brep);
    // UntrimHoles: click the hole's edge, Enter.
    run.typed("UntrimHoles");
    CHECK(run.active() && run.prompt().pickEdges);
    run.input(dn::Input::pickedEdge(id, holeEdge(*holed.brep), P(13, 10, 5)));
    run.typed("");
    CHECK(!run.active());
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000));
    // 10: one undo.
    run.typed("Undo");
    CHECK(near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000 - ON_PI * 9 * 5));
    // Untrim with KeepTrimObjects: the circle stays as a curve.
    const size_t before = doc.objects().size();
    run.typed("Untrim");
    run.typed("KeepTrimObjects");
    const ON_Brep* now = ON_Brep::Cast(doc.find(id)->geometry.get());
    run.input(dn::Input::pickedEdge(id, holeEdge(*now), P(13, 10, 5)));
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == before + 1);  // the clicked loop as a curve
    // UntrimAllHoles on a selected object.
    run.typed("Undo");
    doc.select(id);
    run.typed("UntrimAllHoles");
    CHECK(!run.active() && near(volume(*ON_Brep::Cast(doc.find(id)->geometry.get())), 2000));
}
