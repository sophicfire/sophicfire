// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// DeleteFaces, UnjoinEdge, MergeCoplanarFace, SplitFace (docs/commands/face_edge_edit.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FaceEdit.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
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
int naked(const ON_Brep& b)
{
    int n = 0;
    for (int i = 0; i < b.m_E.Count(); ++i) n += b.m_E[i].TrimCount() == 1;
    return n;
}
// The edge running between two points (either way round).
int edgeBetween(const ON_Brep& b, const ON_3dPoint& p, const ON_3dPoint& q)
{
    for (int i = 0; i < b.m_E.Count(); ++i) {
        const ON_3dPoint a = b.m_E[i].PointAtStart(), z = b.m_E[i].PointAtEnd();
        if ((a.DistanceTo(p) < 1e-9 && z.DistanceTo(q) < 1e-9) || (a.DistanceTo(q) < 1e-9 && z.DistanceTo(p) < 1e-9)) return i;
    }
    return -1;
}
// The face whose middle is nearest p.
int faceNear(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        const double d = b.m_F[i].BoundingBox().Center().DistanceTo(p);
        if (d < bd) bd = d, best = i;
    }
    return best;
}
}  // namespace

TEST(delete_faces)
{
    auto b = box(10, 10, 10);
    // 1: the top gone: five faces, open.
    auto r = dn::deleteFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)});
    CHECK(r.breps.size() == 1 && r.breps[0]->m_F.Count() == 5 && !r.breps[0]->IsSolid() && naked(*r.breps[0]) == 4);
    // 2: all six: refused.
    CHECK(dn::deleteFaces(*b, {0, 1, 2, 3, 4, 5}).breps.empty());
}

TEST(unjoin_edges)
{
    auto b = box(10, 10, 10);
    // 3: one upright edge: still one object, six faces, two open edges.
    auto r = dn::unjoinEdges(*b, {edgeBetween(*b, P(0, 0, 0), P(0, 0, 10))}, tol);
    CHECK(r.breps.size() == 1 && r.breps[0]->m_F.Count() == 6 && naked(*r.breps[0]) == 2 && !r.breps[0]->IsSolid());
    // 4: the top's four edges: the top comes off.
    std::vector<int> ring = {edgeBetween(*b, P(0, 0, 10), P(10, 0, 10)), edgeBetween(*b, P(10, 0, 10), P(10, 10, 10)),
                             edgeBetween(*b, P(10, 10, 10), P(0, 10, 10)), edgeBetween(*b, P(0, 10, 10), P(0, 0, 10))};
    auto off = dn::unjoinEdges(*b, ring, tol);
    CHECK(off.breps.size() == 2);
    if (off.breps.size() == 2) {
        const int a = off.breps[0]->m_F.Count(), c = off.breps[1]->m_F.Count();
        CHECK((a == 1 && c == 5) || (a == 5 && c == 1));
    }
    // An edge already open: refused.
    CHECK(dn::unjoinEdges(*r.breps[0], {edgeBetween(*r.breps[0], P(0, 0, 0), P(0, 0, 10))}, tol).breps.empty());
}

TEST(split_and_merge_faces)
{
    auto b = box(10, 10, 10);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    // 5: the top split along x = 5: seven faces, still closed, the same volume.
    auto r = dn::splitPlanarFace(*b, top, P(5, 0, 10), P(5, 10, 10), tol);
    CHECK(r.breps.size() == 1 && r.breps[0]->m_F.Count() == 7 && r.breps[0]->IsSolid());
    CHECK(r.breps.size() == 1 && std::abs(std::abs(dn::meshVolume(*r.breps[0])) - 1000) < 1e-6);
    // Points inside the face only: the line is carried to the edges.
    auto inner = dn::splitPlanarFace(*b, top, P(2, 3, 10), P(4, 6, 10), tol);
    CHECK(inner.breps.size() == 1 && inner.breps[0]->m_F.Count() == 7 && inner.breps[0]->IsSolid());
    // A line missing the face: refused.
    CHECK(dn::splitPlanarFace(*b, top, P(20, 0, 10), P(20, 10, 10), tol).breps.empty());
    if (r.breps.size() != 1) return;
    // 6: the two halves merged again: six faces.
    const ON_Brep& s = *r.breps[0];
    auto m = dn::mergeTwoFaces(s, faceNear(s, P(2.5, 5, 10)), faceNear(s, P(7.5, 5, 10)), tol);
    CHECK(m.breps.size() == 1 && m.breps[0]->m_F.Count() == 6 && m.breps[0]->IsSolid());
    // 7: the top and a side: refused.
    CHECK(dn::mergeTwoFaces(*b, top, faceTowards(*b, ON_3dVector::XAxis), tol).breps.empty());
    // 8: a cylinder's side: not this time.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    int side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i)
        if (!c->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-6)) side = i;
    auto curved = dn::splitPlanarFace(*c, side, P(5, 0, 2), P(5, 0, 8), tol);
    CHECK(curved.breps.empty() && !curved.why.empty());
}

TEST(face_edit_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // SplitFace: the top, then two points.
    run.typed("SplitFace");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, faceTowards(*cur(), ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("5,0,10");
    run.typed("5,10,10");
    CHECK(!run.active() && cur()->m_F.Count() == 7 && cur()->IsSolid());
    // MergeCoplanarFace: the two halves.
    run.typed("MergeCoplanarFace");
    run.input(dn::Input::pickedFace(id, faceNear(*cur(), P(2.5, 5, 10)), P(2.5, 5, 10)));
    run.input(dn::Input::pickedFace(id, faceNear(*cur(), P(7.5, 5, 10)), P(7.5, 5, 10)));
    CHECK(!run.active() && cur()->m_F.Count() == 6);
    // 9: one undo each.
    run.typed("Undo");
    CHECK(cur()->m_F.Count() == 7);
    run.typed("Undo");
    CHECK(cur()->m_F.Count() == 6 && cur()->IsSolid());
    // DeleteFaces: the top.
    run.typed("DeleteFaces");
    run.input(dn::Input::pickedFace(id, faceTowards(*cur(), ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("");
    CHECK(!run.active() && cur()->m_F.Count() == 5);
    run.typed("Undo");
    // UnjoinEdge round the top: two objects.
    const size_t before = doc.objects().size();
    run.typed("UnjoinEdge");
    for (auto [p, q] : {std::pair{P(0, 0, 10), P(10, 0, 10)}, {P(10, 0, 10), P(10, 10, 10)}, {P(10, 10, 10), P(0, 10, 10)}, {P(0, 10, 10), P(0, 0, 10)}})
        run.input(dn::Input::pickedEdge(id, edgeBetween(*cur(), p, q), p));
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == before + 1);
}

TEST(face_edit_boxes)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // DeleteFaces with a box over the top and a side: both go.
    run.typed("DeleteFaces");
    run.input(dn::Input::pickedFaces({{id, faceTowards(*cur(), ON_3dVector::ZAxis)}, {id, faceTowards(*cur(), ON_3dVector::XAxis)}}));
    run.typed("");
    CHECK(!run.active() && cur()->m_F.Count() == 4);
    run.typed("Undo");
    // UnjoinEdge with a box over the top's four edges: the top comes off.
    const size_t before = doc.objects().size();
    run.typed("UnjoinEdge");
    std::vector<std::pair<std::uint64_t, int>> ring;
    for (auto [p, q] : {std::pair{P(0, 0, 10), P(10, 0, 10)}, {P(10, 0, 10), P(10, 10, 10)}, {P(10, 10, 10), P(0, 10, 10)}, {P(0, 10, 10), P(0, 0, 10)}})
        ring.emplace_back(id, edgeBetween(*cur(), p, q));
    run.input(dn::Input::pickedEdges(ring));
    run.typed("");
    CHECK(!run.active() && doc.objects().size() == before + 1);
}
