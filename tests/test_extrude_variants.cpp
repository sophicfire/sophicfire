// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Extrusions to a point, tapered and along a curve (docs/commands/extrude_variants.md, section 5).
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>

#include "core/CommandRunner.h"
#include "core/Document.h"
#include "core/ExtrudeVariants.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {
ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }
const double tol = 0.001;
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
    return v;  // signed: positive when normals point out
}
bool near(double a, double b) { return std::abs(a - b) < 2e-3 * std::abs(b) + 1e-6; }
ON_PolylineCurve square(double s, double z = 0)
{
    ON_Polyline pl;
    for (auto p : {P(0, 0, z), P(s, 0, z), P(s, s, z), P(0, s, z), P(0, 0, z)}) pl.Append(p);
    return ON_PolylineCurve(pl);
}
std::unique_ptr<ON_Brep> face(const ON_Curve& c)
{
    auto ps = dn::planarSurfaces({&c}, ON_3dVector::ZAxis, tol);
    return ps.breps.empty() ? nullptr : std::move(ps.breps[0]);
}
}  // namespace

TEST(extrude_to_point)
{
    std::string why;
    // 1: a circle to (0,0,10): a cone surface; the disc: a cone, volume pi 25 10 / 3.
    ON_ArcCurve circle(ON_Circle(ON_xy_plane, 5));
    auto cone = dn::extrudeCurveToPoint(circle, P(0, 0, 10), false, tol, why);
    CHECK(cone && !cone->IsSolid() && cone->m_F.Count() == 1);
    auto disc = face(circle);
    auto solid = dn::extrudeSurfaceToPoint(*disc, P(0, 0, 10), true, tol, why);
    CHECK(solid && solid->IsSolid() && near(volume(*solid), ON_PI * 25 * 10 / 3));
    // 2: a 10 x 10 square to (5,5,6): a pyramid of 200.
    auto sq = square(10);
    auto pyr = dn::extrudeSurfaceToPoint(*face(sq), P(5, 5, 6), true, tol, why);
    CHECK(pyr && pyr->IsSolid() && pyr->m_F.Count() == 5 && near(volume(*pyr), 200));
    // The curve with Solid: the same pyramid; without: four triangles.
    auto pc = dn::extrudeCurveToPoint(sq, P(5, 5, 6), true, tol, why);
    CHECK(pc && pc->IsSolid() && near(volume(*pc), 200));
    auto open = dn::extrudeCurveToPoint(sq, P(5, 5, 6), false, tol, why);
    CHECK(open && !open->IsSolid() && open->m_F.Count() == 4);
    // 9: the point in the curve's plane: refused.
    why.clear();
    CHECK(!dn::extrudeCurveToPoint(sq, P(20, 20, 0), false, tol, why) && !why.empty());
}

TEST(extrude_tapered)
{
    std::string why;
    auto sq = square(10);
    const double t5 = std::tan(5 * ON_PI / 180);
    // 3: 5 high at 5 degrees: the top 10 - 2*5*tan5 a side; four sloping faces in one polysurface.
    auto walls = dn::extrudeCurveTapered(sq, ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, false, tol, why);
    CHECK(walls && walls->m_F.Count() == 4 && !walls->IsSolid());
    if (walls) {
        const ON_BoundingBox bb = walls->BoundingBox();
        CHECK(std::abs(bb.m_max.z - 5) < 1e-9);
        // The top edge's length.
        double top = 0;
        for (int i = 0; i < walls->m_E.Count(); ++i) {
            const ON_BrepEdge& e = walls->m_E[i];
            if (std::abs(e.PointAtStart().z - 5) < 1e-9 && std::abs(e.PointAtEnd().z - 5) < 1e-9)
                top = std::max(top, e.PointAtStart().DistanceTo(e.PointAtEnd()));
        }
        CHECK(std::abs(top - (10 - 2 * 5 * t5)) < 1e-6);
    }
    // 4: the face: a closed frustum; volume h/3 (A1 + A2 + sqrt(A1 A2)).
    const double a = 10, b = 10 - 2 * 5 * t5;
    const double frustum = 5.0 / 3 * (a * a + b * b + a * b);
    auto solid = dn::extrudeSurfaceTapered(*face(sq), ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, true, tol, why);
    CHECK(solid && solid->IsSolid() && near(volume(*solid), frustum));
    // The curve with Solid: the same.
    auto cs = dn::extrudeCurveTapered(sq, ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, true, tol, why);
    CHECK(cs && cs->IsSolid() && near(volume(*cs), frustum));
    // The square drawn the other way round: still drawn in.
    ON_PolylineCurve rev = sq;
    rev.Reverse();
    auto rs = dn::extrudeCurveTapered(rev, ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, true, tol, why);
    CHECK(rs && rs->IsSolid() && near(volume(*rs), frustum));
    // 5: -5 degrees: the top larger.
    const double c = 10 + 2 * 5 * t5;
    auto out = dn::extrudeSurfaceTapered(*face(sq), ON_3dVector(0, 0, 5), -5 * ON_PI / 180, false, true, tol, why);
    CHECK(out && out->IsSolid() && near(volume(*out), 5.0 / 3 * (a * a + c * c + a * c)));
    // 6: 60 degrees, 10 high: refused.
    why.clear();
    CHECK(!dn::extrudeSurfaceTapered(*face(sq), ON_3dVector(0, 0, 10), ON_PI / 3, false, true, tol, why) && !why.empty());
    // Both sides: two frustums back to back.
    auto both = dn::extrudeSurfaceTapered(*face(sq), ON_3dVector(0, 0, 5), 5 * ON_PI / 180, true, true, tol, why);
    CHECK(both && both->IsSolid() && near(volume(*both), 2 * frustum));
    // A circle at 5 degrees: a cone frustum, radius 5 to 5 - 5 tan5.
    ON_ArcCurve circle(ON_Circle(ON_xy_plane, 5));
    const double r2 = 5 - 5 * t5;
    auto cf = dn::extrudeCurveTapered(circle, ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, true, tol, why);
    CHECK(cf && cf->IsSolid() && near(volume(*cf), ON_PI * 5.0 / 3 * (25 + r2 * r2 + 5 * r2)));
    // A square face with a square hole: the outside draws in, the hole grows.
    ON_PolylineCurve hole;
    {
        ON_Polyline pl;
        for (auto p : {P(3, 3), P(7, 3), P(7, 7), P(3, 7), P(3, 3)}) pl.Append(p);
        hole = ON_PolylineCurve(pl);
    }
    auto ring = dn::planarSurfaces({&sq, &hole}, ON_3dVector::ZAxis, tol);
    CHECK(ring.breps.size() == 1);
    if (ring.breps.size() == 1) {
        auto tube = dn::extrudeSurfaceTapered(*ring.breps[0], ON_3dVector(0, 0, 5), 5 * ON_PI / 180, false, true, tol, why);
        const double h = 4, h2 = 4 + 2 * 5 * t5;
        CHECK(tube && tube->IsSolid() && near(volume(*tube), frustum - 5.0 / 3 * (h * h + h2 * h2 + h * h2)));
    }
}

TEST(extrude_along)
{
    std::string why;
    // 7: a circle along an arc: moved, not turned (every section level).
    ON_ArcCurve circle(ON_Circle(ON_xy_plane, 1));
    ON_ArcCurve path(ON_Arc(P(0, 0, 0), P(5, 0, 5), P(10, 0, 0)));
    auto tube = dn::extrudeCurveAlong(circle, path, false, tol, why);
    CHECK(tube && tube->m_F.Count() >= 1);
    if (tube) {
        const ON_BoundingBox bb = tube->BoundingBox();
        CHECK(std::abs(bb.m_min.x + 1) < 1e-3 && std::abs(bb.m_max.x - 11) < 1e-3 && std::abs(bb.m_max.z - 5) < 1e-3);
    }
    // 8: a rectangle face along a straight line: the same as extruding it straight.
    auto sq = square(10);
    ON_LineCurve line(P(0, 0, 0), P(0, 0, 7));
    auto box = dn::extrudeSurfaceAlong(*face(sq), line, true, tol, why);
    CHECK(box && box->IsSolid() && near(volume(*box), 700));
    // Along a bent path (a polyline): one solid made of both stretches, the curve kept level.
    ON_Polyline bent;
    for (auto p : {P(0, 0, 0), P(0, 0, 4), P(6, 0, 7)}) bent.Append(p);
    ON_PolylineCurve bentPath(bent);
    auto two = dn::extrudeCurveAlong(sq, bentPath, true, tol, why);
    CHECK(two && two->IsSolid() && near(volume(*two), 100 * 7));
}

TEST(extrude_variant_commands)
{
    dn::Document doc;
    dn::CommandRunner run{doc};
    std::string said;  // batch 28B: the closing line says what was made
    run.onMessage([&](const std::string& m) { said = m; });
    auto sq = square(10);
    // ExtrudeSrfToPoint on a selected square face, apex typed: a pyramid (Solid by default for surfaces).
    const auto f = doc.add(*face(sq));
    doc.select(f);
    run.typed("ExtrudeSrfToPoint");
    CHECK(run.active());
    run.typed("5,5,6");
    CHECK(!run.active() && doc.objects().size() == 2 && said.rfind("1 solid made.", 0) == 0);
    const ON_Brep* pyr = ON_Brep::Cast(doc.objects().back().geometry.get());
    CHECK(pyr && pyr->IsSolid() && near(volume(*pyr), 200));
    // 10: one undo takes it away.
    run.typed("Undo");
    CHECK(doc.objects().size() == 1);
    // ExtrudeCrvTapered: the curve, DraftAngle 10, height 5, Solid.
    doc.clearSelection();
    const auto c = doc.add(sq);
    doc.select(c);
    run.typed("ExtrudeCrvTapered");
    run.typed("DraftAngle");
    run.typed("10");
    run.typed("Solid");
    run.typed("5");
    CHECK(!run.active());
    const ON_Brep* fr = ON_Brep::Cast(doc.objects().back().geometry.get());
    const double b = 10 - 2 * 5 * std::tan(10 * ON_PI / 180);
    CHECK(fr && fr->IsSolid() && near(volume(*fr), 5.0 / 3 * (100 + b * b + 10 * b)));
    // ExtrudeCrvAlongCrv: the square along a line picked near its far end runs the other way (down).
    const auto line = doc.add(ON_LineCurve(P(20, 0, 0), P(20, 0, 7)));
    doc.clearSelection();
    doc.select(c);
    const size_t before = doc.objects().size();
    run.typed("ExtrudeCrvAlongCrv");
    CHECK(run.active() && run.prompt().pickCurve);
    run.input(dn::Input::pickedCurve(line, P(20, 0, 6.5)));
    CHECK(!run.active() && doc.objects().size() == before + 1 && said.rfind("1 polysurface made.", 0) == 0);
    const ON_BoundingBox bb = doc.objects().back().geometry->BoundingBox();
    CHECK(std::abs(bb.m_min.z + 7) < 1e-6 && std::abs(bb.m_max.z) < 1e-6);
}
