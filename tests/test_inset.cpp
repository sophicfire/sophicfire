// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Inset (docs/commands/inset.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/Inset.h"
#include "core/PushPull.h"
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
// The face whose corner points' middle is nearest p, among those in the plane z = p.z.
int faceNear(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_BoundingBox fb;
        const ON_BrepFace& f = b.m_F[i];
        for (int li = 0; li < f.LoopCount(); ++li)
            for (int ti = 0; ti < f.Loop(li)->TrimCount(); ++ti)
                if (const ON_BrepEdge* e = f.Loop(li)->Trim(ti)->Edge()) {
                    fb.Set(e->PointAtStart(), true);
                    fb.Set(e->PointAtEnd(), true);
                }
        const double d = fb.Center().DistanceTo(p);
        if (d < bd) bd = d, best = i;
    }
    return best;
}
double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
bool near(double a, double b) { return std::abs(a - b) < 1e-6 * std::abs(b) + 1e-6; }
}  // namespace

TEST(inset_box)
{
    auto b = box(10, 10, 10);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    // 1: inset 2 with corner lines: the top becomes 5 faces (10 in all), still closed, 1000.
    auto r = dn::insetFaces(*b, {top}, 2, true, tol);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == 10 && near(volume(*r.brep), 1000));
    // 2: no corner lines: 7 faces.
    auto plain = dn::insetFaces(*b, {top}, 2, false, tol);
    CHECK(plain.brep && plain.brep->IsSolid() && plain.brep->m_F.Count() == 7);
    // 3: the middle pushed in 3: a 6 x 6 x 3 pocket.
    if (r.brep) {
        std::string why;
        auto reg = dn::faceRegion(*r.brep, faceNear(*r.brep, P(5, 5, 10)), tol, why);
        CHECK(reg.has_value());
        if (reg) {
            auto pocket = dn::pushPull(*r.brep, *reg, -3, tol);
            CHECK(pocket.brep && pocket.brep->IsSolid() && near(volume(*pocket.brep), 1000 - 108));
        }
    }
    // 4: the top and a side at once, 1 each.
    auto two = dn::insetFaces(*b, {top, faceTowards(*b, ON_3dVector::XAxis)}, 1, true, tol);
    CHECK(two.brep && two.brep->IsSolid() && two.brep->m_F.Count() == 14);
    // 5: 6 into a box of 10: refused.
    CHECK(!dn::insetFaces(*b, {top}, 6, true, tol).brep);
    // The distance from a point on the top to its edge.
    CHECK(near(dn::distanceToFaceEdge(*b, top, P(3, 5, 10)), 3));
}

TEST(inset_cylinder)
{
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    int cap = -1, side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i) {
        ON_Plane pl;
        if (c->m_F[i].SurfaceOf()->IsPlanar(&pl, 1e-6)) {
            if (c->m_F[i].BoundingBox().m_min.z > 5) cap = i;
        } else {
            side = i;
        }
    }
    // 6: the round top: a small disc and a ring (no corners).
    auto r = dn::insetFaces(*c, {cap}, 1, true, tol);
    CHECK(r.brep && r.brep->IsSolid() && r.brep->m_F.Count() == c->m_F.Count() + 1);
    // 7: the side: not this time.
    auto s = dn::insetFaces(*c, {side}, 1, true, tol);
    CHECK(!s.brep && !s.why.empty());
}

TEST(inset_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // By default no corner lines (Corners=None): the middle and one band.
    run.typed("Inset");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, faceTowards(*cur(), ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("");
    run.typed("2");
    CHECK(!run.active() && cur()->m_F.Count() == 7);
    // 8: one undo.
    run.typed("Undo");
    CHECK(cur()->m_F.Count() == 6);
    // Corners=Lines, the distance given by a point 3 in from the edge.
    run.typed("Inset");
    run.input(dn::Input::pickedFace(id, faceTowards(*cur(), ON_3dVector::ZAxis), P(5, 5, 10)));
    run.typed("Corners");
    run.typed("");
    run.input(dn::Input::picked(P(3, 5, 10)));
    CHECK(!run.active() && cur()->m_F.Count() == 10);
}

TEST(inset_then_push_keeps_corner_lines)
{
    // A 30 x 20 top inset 3, its middle pushed in 4: the frame keeps exactly its four corner lines (no line carried
    // on across the frame).
    auto b = box(30, 20, 10);
    auto r = dn::insetFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, 3, true, tol);
    CHECK(r.brep != nullptr);
    if (!r.brep) return;
    std::string why;
    auto reg = dn::faceRegion(*r.brep, faceNear(*r.brep, P(15, 10, 10)), tol, why);
    CHECK(reg.has_value());
    if (!reg) return;
    auto pocket = dn::pushPull(*r.brep, *reg, -4, tol);
    CHECK(pocket.brep && pocket.brep->IsSolid() && near(volume(*pocket.brep), 6000 - 24 * 14 * 4));
    if (!pocket.brep) return;
    int diagonals = 0, frameFaces = 0;
    for (int i = 0; i < pocket.brep->m_E.Count(); ++i) {
        const ON_3dPoint a = pocket.brep->m_E[i].PointAtStart(), z = pocket.brep->m_E[i].PointAtEnd();
        if (std::abs(a.z - 10) < 1e-6 && std::abs(z.z - 10) < 1e-6 && std::abs(a.x - z.x) > 1e-6 && std::abs(a.y - z.y) > 1e-6) ++diagonals;
    }
    for (int i = 0; i < pocket.brep->m_F.Count(); ++i) {
        const ON_BoundingBox fb = pocket.brep->m_F[i].BoundingBox();
        if (std::abs(fb.m_min.z - 10) < 1e-6 && std::abs(fb.m_max.z - 10) < 1e-6) ++frameFaces;
    }
    CHECK(diagonals == 4);
    CHECK(frameFaces == 4);
}

// The smallest face whose outline holds p (inside nested rings: the innermost).
int innermost(const ON_Brep& b, const ON_3dPoint& p)
{
    int best = -1;
    double bd = 1e300;
    for (int i = 0; i < b.m_F.Count(); ++i) {
        ON_BoundingBox fb;
        const ON_BrepLoop* outer = b.m_F[i].OuterLoop();
        for (int ti = 0; outer && ti < outer->TrimCount(); ++ti) fb.Union(outer->Trim(ti)->Edge()->BoundingBox());
        fb.m_min -= ON_3dVector(1e-6, 1e-6, 1e-6);
        fb.m_max += ON_3dVector(1e-6, 1e-6, 1e-6);
        if (!fb.IsPointIn(p)) continue;
        const double d = fb.Diagonal().Length();
        if (d < bd) bd = d, best = i;
    }
    return best;
}

TEST(push_band_keeps_nested_inset_lines)
{
    // The markup of 2026-11-11 10:30: insets inside insets (rings inside rings); one ring pushed in leaves the
    // rings inside it as they were.
    auto b = box(30, 20, 10);
    auto one = dn::insetFaces(*b, {faceTowards(*b, ON_3dVector::ZAxis)}, 2, false, tol);
    CHECK(one.brep != nullptr);
    if (!one.brep) return;
    auto two = dn::insetFaces(*one.brep, {innermost(*one.brep, P(15, 10, 10))}, 2, false, tol);
    CHECK(two.brep != nullptr);
    if (!two.brep) return;
    auto three = dn::insetFaces(*two.brep, {innermost(*two.brep, P(15, 10, 10))}, 2, false, tol);
    CHECK(three.brep != nullptr);
    if (!three.brep) return;
    // Rings: the outer band (2 wide), the next ring (x 2..28 minus 4..26), the next (4..26 minus 6..24), the middle.
    const ON_Brep& m = *three.brep;
    // The second ring: the face holding the point (3, 10, 10).
    int ring = -1;
    for (int i = 0; i < m.m_F.Count() && ring < 0; ++i) {
        ON_BoundingBox fb;
        const ON_BrepFace& f = m.m_F[i];
        const ON_BrepLoop* outer = f.OuterLoop();
        for (int ti = 0; outer && ti < outer->TrimCount(); ++ti) fb.Union(outer->Trim(ti)->Edge()->BoundingBox());
        if (std::abs(fb.m_min.x - 2) < 1e-6 && std::abs(fb.m_max.x - 28) < 1e-6 && f.LoopCount() == 2) ring = i;
    }
    CHECK(ring >= 0);
    if (ring < 0) return;
    std::string why;
    auto reg = dn::faceRegion(m, ring, tol, why);
    CHECK(reg.has_value());
    if (!reg) return;
    auto r = dn::pushPull(m, *reg, -3, tol);
    // The trench: (26 x 16 - 22 x 12) x 3 = (416 - 264) x 3 = 456.
    CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), 6000 - 456));
    // The two rings inside it keep their line: an edge on the outline x 6..24, y 6..14 at z = 10.
    bool inner = false;
    for (int i = 0; r.brep && i < r.brep->m_E.Count(); ++i) {
        const ON_3dPoint a = r.brep->m_E[i].PointAtStart(), z = r.brep->m_E[i].PointAtEnd();
        inner = inner || (std::abs(a.z - 10) < 1e-6 && std::abs(z.z - 10) < 1e-6 && std::abs(a.y - 6) < 1e-6 && std::abs(z.y - 6) < 1e-6 &&
                          std::abs(std::abs(a.x - z.x) - 18) < 1e-6);
    }
    CHECK(inner);
}

TEST(push_rings_down_one_after_another)
{
    // The markup of 2026-11-11 10:48: rings inset one inside another, pushed down one after another, each next to
    // a pocket pushed before. A 40 x 30 x 10 box, inset 3 three times: the middle 22 x 12 (264), the ring round it
    // 28 x 18 less that (240), the next 34 x 24 less that (312).
    auto b = box(40, 30, 10);
    std::unique_ptr<ON_Brep> cur = std::make_unique<ON_Brep>(*b);
    for (int k = 0; k < 3; ++k) {
        auto r = dn::insetFaces(*cur, {innermost(*cur, P(20, 15, 10))}, 3, false, tol);
        CHECK(r.brep != nullptr);
        if (!r.brep) return;
        cur = std::move(r.brep);
    }
    // The faces at the top holding a point: the smallest round it.
    auto push = [&](const ON_3dPoint& at, double d, double expect) {
        std::string why;
        auto reg = dn::faceRegion(*cur, innermost(*cur, at), tol, why);
        CHECK(reg.has_value());
        if (!reg) return false;
        auto r = dn::pushPull(*cur, *reg, d, tol);
        CHECK(r.brep && r.brep->IsSolid() && near(volume(*r.brep), expect));
        if (!r.brep) return false;
        cur = std::move(r.brep);
        return true;
    };
    if (!push(P(20, 15, 10), -6, 12000 - 264 * 6)) return;          // the middle
    if (!push(P(20, 7.5, 10), -3, 10416 - 240 * 3)) return;         // the ring next to it (its inner edge on the pocket)
    push(P(20, 4.5, 10), -1.5, 9696 - 312 * 1.5);                    // and the next ring out
}
