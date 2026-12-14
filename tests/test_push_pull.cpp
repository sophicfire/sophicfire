// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// PushPull (docs/commands/push_pull.md, section 5).
#include <cmath>
#include <memory>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/FaceEdit.h"
#include "core/MoveFace.h"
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
void bb_add(ON_BoundingBox& bb, const ON_BrepEdge& e)
{
    bb.Set(e.PointAtStart(), true);
    bb.Set(e.PointAtEnd(), true);
}
double volume(const ON_Brep& b) { return std::abs(dn::meshVolume(b)); }
bool near(double a, double b) { return std::abs(a - b) < 1e-6 * std::abs(b) + 1e-6; }
ON_PolylineCurve square(double x0, double y0, double s, double z)
{
    ON_Polyline pl;
    for (auto p : {P(x0, y0, z), P(x0 + s, y0, z), P(x0 + s, y0 + s, z), P(x0, y0 + s, z), P(x0, y0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
dn::PushPullResult pullFace(const ON_Brep& b, int face, double d)
{
    std::string why;
    auto reg = dn::faceRegion(b, face, tol, why);
    if (!reg) return {nullptr, why};
    return dn::pushPull(b, *reg, d, tol);
}
}  // namespace

TEST(push_pull_faces)
{
    auto b = box(10, 10, 10);
    const int top = faceTowards(*b, ON_3dVector::ZAxis);
    // 1, 2: the whole top out 5, in 3.
    auto up = pullFace(*b, top, 5);
    CHECK(up.brep && up.brep->IsSolid() && up.brep->m_F.Count() == 6 && near(volume(*up.brep), 1500));
    auto down = pullFace(*b, top, -3);
    CHECK(down.brep && down.brep->IsSolid() && near(volume(*down.brep), 700));
    // 7: deeper than the solid: refused.
    CHECK(!pullFace(*b, top, -12).brep);
    // 3: the top split at x = 5, the left half up 4: a step.
    auto split = dn::splitPlanarFace(*b, top, P(5, 0, 10), P(5, 10, 10), tol);
    CHECK(split.breps.size() == 1);
    if (split.breps.size() == 1) {
        const ON_Brep& s = *split.breps[0];
        auto step = pullFace(s, faceNear(s, P(2.5, 5, 10)), 4);
        CHECK(step.brep && step.brep->IsSolid() && near(volume(*step.brep), 1200));
        // ... and pushed in 4: a step down.
        auto stepDown = pullFace(s, faceNear(s, P(2.5, 5, 10)), -4);
        CHECK(stepDown.brep && stepDown.brep->IsSolid() && near(volume(*stepDown.brep), 800));
        // The step: one face at x = 5 facing +x between z 10 and 14.
        bool stepFace = false;
        for (int i = 0; step.brep && i < step.brep->m_F.Count(); ++i) {
            ON_BoundingBox fb;
            const ON_BrepFace& sf = step.brep->m_F[i];
            for (int li = 0; li < sf.LoopCount(); ++li)
                for (int ti = 0; ti < sf.Loop(li)->TrimCount(); ++ti)
                    if (const ON_BrepEdge* e = sf.Loop(li)->Trim(ti)->Edge()) bb_add(fb, *e);
            stepFace = stepFace || (std::abs(fb.m_min.x - 5) < 1e-6 && std::abs(fb.m_max.x - 5) < 1e-6 && std::abs(fb.m_min.z - 10) < 1e-6 &&
                                    std::abs(fb.m_max.z - 14) < 1e-6);
        }
        CHECK(stepFace);
    }
    // 8: a cylinder's side: not this time.
    ON_Cylinder cyl(ON_Circle(ON_xy_plane, 5), 10);
    std::unique_ptr<ON_Brep> c(ON_BrepCylinder(cyl, true, true));
    int side = -1;
    for (int i = 0; i < c->m_F.Count(); ++i)
        if (!c->m_F[i].SurfaceOf()->IsPlanar(nullptr, 1e-6)) side = i;
    std::string why;
    CHECK(!dn::faceRegion(*c, side, tol, why) && !why.empty());
}

TEST(push_pull_curves)
{
    auto b = box(10, 10, 10);
    auto sq = square(3, 3, 4, 10);
    std::string why;
    auto reg = dn::curveRegion(*b, sq, tol, why);
    CHECK(reg.has_value());
    if (!reg) return;
    // 4: a pocket 2 deep; 5: a boss 3 high; 6: right through: a square hole.
    auto pocket = dn::pushPull(*b, *reg, -2, tol);
    CHECK(pocket.brep && pocket.brep->IsSolid() && near(volume(*pocket.brep), 1000 - 32));
    auto boss = dn::pushPull(*b, *reg, 3, tol);
    CHECK(boss.brep && boss.brep->IsSolid() && near(volume(*boss.brep), 1000 + 48));
    auto hole = dn::pushPull(*b, *reg, -10, tol);
    CHECK(hole.brep && hole.brep->IsSolid() && near(volume(*hole.brep), 1000 - 160));
    // A curve off every face: refused.
    auto off = square(3, 3, 4, 12);
    CHECK(!dn::curveRegion(*b, off, tol, why));
}

TEST(push_pull_command)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    auto b = box(10, 10, 10);
    const auto id = doc.add(*b);
    auto cur = [&] { return ON_Brep::Cast(doc.find(id)->geometry.get()); };
    // The top, out 5 (typed).
    run.typed("PushPull");
    CHECK(run.active() && run.prompt().pickFaces);
    run.input(dn::Input::pickedFace(id, faceTowards(*cur(), ON_3dVector::ZAxis), P(5, 5, 10)));
    CHECK(run.active() && run.prompt().constrainTo.has_value());
    run.typed("5");
    CHECK(!run.active() && near(volume(*cur()), 1500));
    // 9: one undo.
    run.typed("Undo");
    CHECK(near(volume(*cur()), 1000));
    // A square drawn on the top, selected first, pushed in 2 by a point.
    const auto c = doc.add(square(3, 3, 4, 10));
    doc.select(c);
    run.typed("PushPull");
    CHECK(run.active() && run.prompt().constrainTo.has_value());
    run.input(dn::Input::picked(P(5, 5, 8)));
    CHECK(!run.active() && near(volume(*cur()), 1000 - 32) && doc.find(c) != nullptr);
}

TEST(push_pull_keeps_other_split_lines)
{
    // The markup of 2026-11-11 09:10: the top split into a strip and the rest, the rest split again by a line
    // across it; pulling (or pushing) the strip must leave that other line.
    auto b = box(20, 20, 10);
    auto first = dn::splitPlanarFace(*b, faceTowards(*b, ON_3dVector::ZAxis), P(5, 0, 10), P(5, 20, 10), tol);
    CHECK(first.breps.size() == 1);
    if (first.breps.size() != 1) return;
    const ON_Brep& one = *first.breps[0];
    auto second = dn::splitPlanarFace(one, faceNear(one, P(12.5, 10, 10)), P(5, 12, 10), P(20, 12, 10), tol);
    CHECK(second.breps.size() == 1);
    if (second.breps.size() != 1) return;
    const ON_Brep& two = *second.breps[0];
    auto hasLine = [](const ON_Brep& r) {  // an edge along y = 12 at z = 10 between x = 5 and 20
        for (int i = 0; i < r.m_E.Count(); ++i) {
            const ON_3dPoint a = r.m_E[i].PointAtStart(), z = r.m_E[i].PointAtEnd();
            if (std::abs(a.y - 12) < 1e-6 && std::abs(z.y - 12) < 1e-6 && std::abs(a.z - 10) < 1e-6 && std::abs(z.z - 10) < 1e-6) return true;
        }
        return false;
    };
    CHECK(hasLine(two));
    auto up = pullFace(two, faceNear(two, P(2.5, 10, 10)), 6);
    CHECK(up.brep && up.brep->IsSolid() && near(volume(*up.brep), 4000 + 600) && hasLine(*up.brep));
    auto down = pullFace(two, faceNear(two, P(2.5, 10, 10)), -4);
    CHECK(down.brep && down.brep->IsSolid() && near(volume(*down.brep), 4000 - 400) && hasLine(*down.brep));
}

TEST(push_pull_beside_a_wall)
{
    // The markup of 2026-11-11 09:17: a face split in two, running up against a wall; one part pulled out or
    // pushed in. Box 20 x 20 x 10, its top split at x = 8 and the left part pulled up 10 (the wall at x = 8), then
    // the lower right part split at y = 10.
    auto b = box(20, 20, 10);
    auto s1 = dn::splitPlanarFace(*b, faceTowards(*b, ON_3dVector::ZAxis), P(8, 0, 10), P(8, 20, 10), tol);
    CHECK(s1.breps.size() == 1);
    if (s1.breps.size() != 1) return;
    auto raised = pullFace(*s1.breps[0], faceNear(*s1.breps[0], P(4, 10, 10)), 10);
    CHECK(raised.brep && near(volume(*raised.brep), 5600));
    if (!raised.brep) return;
    auto s2 = dn::splitPlanarFace(*raised.brep, faceNear(*raised.brep, P(14, 10, 10)), P(8, 10, 10), P(20, 10, 10), tol);
    CHECK(s2.breps.size() == 1);
    if (s2.breps.size() != 1) return;
    const ON_Brep& m = *s2.breps[0];
    const int part = faceNear(m, P(14, 5, 10));
    auto up = pullFace(m, part, 3);
    CHECK(up.brep && up.brep->IsSolid() && near(volume(*up.brep), 5600 + 120 * 3));
    auto down = pullFace(m, part, -4);
    CHECK(down.brep && down.brep->IsSolid() && near(volume(*down.brep), 5600 - 120 * 4));
    // MoveFace can now move both parts of a split face together.
    std::vector<int> both = {faceNear(m, P(14, 5, 10)), faceNear(m, P(14, 15, 10))};
    auto moved = dn::moveFaces(m, both, ON_3dVector(0, 0, 2), true, tol);
    CHECK(moved.brep && moved.brep->IsSolid() && near(volume(*moved.brep), 5600 + 240 * 2));
}
