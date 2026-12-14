// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// EndBulge (docs/commands/end_bulge.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "core/CommandRunner.h"
#include "core/EndBulge.h"
#include "core/SplitBrep.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

ON_NurbsCurve cubic(const std::vector<ON_3dPoint>& pts, int degree = 3)
{
    ON_NurbsCurve n(3, false, degree + 1, int(pts.size()));
    ON_MakeClampedUniformKnotVector(degree + 1, int(pts.size()), n.m_knot, 1.0);
    for (int i = 0; i < int(pts.size()); ++i) n.SetCV(i, pts[size_t(i)]);
    return n;
}

struct EndLook {
    ON_3dPoint at;
    ON_3dVector dir;
    double bend = 0;
};
EndLook startOf(const ON_Curve& c)
{
    ON_3dPoint p;
    ON_3dVector d1, d2;
    c.Ev2Der(c.Domain().Min(), p, d1, d2, 1);
    EndLook e{p, d1, 0};
    const double l = d1.Length();
    e.bend = ON_CrossProduct(d1, d2).Length() / (l * l * l);
    e.dir.Unitize();
    return e;
}

ON_3dPoint cv(const ON_NurbsCurve& n, int i)
{
    ON_3dPoint p;
    n.GetCV(i, p);
    return p;
}

std::unique_ptr<ON_Brep> wavy(int cv)
{
    ON_NurbsSurface s(3, false, 4, 4, cv, cv);
    ON_MakeClampedUniformKnotVector(4, cv, s.m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, cv, s.m_knot[1], 1.0);
    for (int i = 0; i < cv; ++i)
        for (int j = 0; j < cv; ++j) s.SetCV(i, j, P(10.0 * i, 10.0 * j, 4 * std::sin(i * 1.3) * std::cos(j * 0.9)));
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = new ON_NurbsSurface(s);
    b->Create(srf);
    return b;
}

int edgeOnSide(const ON_Brep& b, ON_Surface::ISO iso)
{
    for (int t = 0; t < b.m_T.Count(); ++t)
        if (b.m_T[t].m_iso == iso) return b.m_T[t].m_ei;
    return -1;
}

// The normal curvature across the u = const side at (u, v): along u.
double bendAcrossU(const ON_Surface& s, double u, double v, ON_3dVector& normal)
{
    ON_3dPoint p;
    ON_3dVector su, sv, suu, suv, svv;
    s.Ev2Der(u, v, p, su, sv, suu, suv, svv);
    normal = ON_CrossProduct(su, sv);
    normal.Unitize();
    return (suu * normal) / (su * su);
}

}  // namespace

TEST(end_bulge_1_3_8_curves)
{
    const ON_NurbsCurve c = cubic({P(0, 0), P(5, 4), P(10, 2), P(15, 7), P(20, 3), P(25, 6)});
    const EndLook before = startOf(c);
    // 1: Curvature kept: the start, its direction and its bending as they were; the far end untouched.
    dn::BulgeResult r = dn::bulgeCurveEnd(c, false, 1.5, true);
    CHECK(r.geometry && r.curvatureKept);
    if (const auto* n = ON_NurbsCurve::Cast(r.geometry.get())) {
        const EndLook after = startOf(*n);
        CHECK(after.at.DistanceTo(before.at) < 1e-12 && after.dir * before.dir > 1 - 1e-12);
        CHECK(std::abs(after.bend / before.bend - 1) < 1e-6);
        for (int i = 3; i < 6; ++i) CHECK(cv(*n, i).DistanceTo(cv(c, i)) < 1e-12);
        CHECK(std::abs(cv(*n, 1).DistanceTo(cv(*n, 0)) / cv(c, 1).DistanceTo(cv(c, 0)) - 1.5) < 1e-12);
    }
    // 2: Tangency only: the third point where it was, the bending changed.
    dn::BulgeResult t = dn::bulgeCurveEnd(c, false, 1.5, false);
    if (const auto* n = ON_NurbsCurve::Cast(t.geometry.get())) {
        CHECK(cv(*n, 2).DistanceTo(cv(c, 2)) < 1e-12 && !t.curvatureKept);
        CHECK(std::abs(startOf(*n).bend / before.bend - 1) > 0.01 && startOf(*n).dir * before.dir > 1 - 1e-12);
    }
    // 3: Half: the second point half as far from the start. And the end of the curve (not its start).
    dn::BulgeResult h = dn::bulgeCurveEnd(c, true, 0.5, true);
    if (const auto* n = ON_NurbsCurve::Cast(h.geometry.get())) {
        CHECK(std::abs(cv(*n, 4).DistanceTo(cv(*n, 5)) / cv(c, 4).DistanceTo(cv(c, 5)) - 0.5) < 1e-12);
        for (int i = 0; i < 3; ++i) CHECK(cv(*n, i).DistanceTo(cv(c, i)) < 1e-12);
    }
    // 8: an arc (rational): the end and its direction kept.
    const ON_ArcCurve arc(ON_Arc(ON_Circle(ON_Plane::World_xy, 10), ON_PI / 2));
    dn::BulgeResult a = dn::bulgeCurveEnd(arc, false, 1.2, false);
    CHECK(a.geometry != nullptr);
    if (const auto* n = ON_Curve::Cast(a.geometry.get())) {
        const EndLook was = startOf(arc), now = startOf(*n);
        CHECK(now.at.DistanceTo(was.at) < 1e-12 && now.dir * was.dir > 1 - 1e-12 && n->PointAtEnd().DistanceTo(arc.PointAtEnd()) < 1e-12);
    }
}

TEST(end_bulge_6_7_9_refused)
{
    // 6: a polyline: nothing to adjust.
    ON_3dPointArray pl;
    pl.Append(P(0, 0)), pl.Append(P(5, 0)), pl.Append(P(5, 5));
    dn::BulgeResult r = dn::bulgeCurveEnd(ON_PolylineCurve(pl), false, 1.5, true);
    CHECK(!r.geometry && r.why.find("degree 1") != std::string::npos);
    // 7: degree 2, three points: done, keeping the tangent only.
    dn::BulgeResult q = dn::bulgeCurveEnd(cubic({P(0, 0), P(5, 5), P(10, 0)}, 2), false, 1.5, true);
    CHECK(q.geometry && !q.curvatureKept);
    // 9: a trimmed edge (a hole's): not the surface's own edge.
    auto w = wavy(6);
    const ON_Surface* s = w->m_F[0].SurfaceOf();
    ON_3dPointArray a2, a3;
    for (int i = 0; i <= 32; ++i) {
        const double u = 0.5 + 0.15 * std::cos(2 * ON_PI * i / 32), v = 0.5 + 0.15 * std::sin(2 * ON_PI * i / 32);
        a2.Append(P(u, v)), a3.Append(s->PointAt(u, v));
    }
    ON_PolylineCurve uv(a2), c3(a3);
    dn::SplitResult cut = dn::splitFaces(*w, {dn::FaceCurve{0, &uv, &c3}}, 0.001);
    CHECK(cut.brep != nullptr);
    if (cut.brep) {
        int holeEdge = -1;
        for (int e = 0; e < cut.brep->m_E.Count(); ++e)
            if (cut.brep->m_T[cut.brep->m_E[e].m_ti[0]].m_iso == ON_Surface::not_iso) holeEdge = e;
        dn::BulgeResult h = dn::bulgeSurfaceEdge(*cut.brep, holeEdge, 1.5, true);
        CHECK(!h.geometry && h.why.find("trim") != std::string::npos);
    }
}

TEST(end_bulge_4_5_surfaces)
{
    // 4: a surface's west side (u at its least), ratio 2: the side as it was, the direction across it and the bending
    // across it as they were.
    auto w = wavy(6);
    const int west = edgeOnSide(*w, ON_Surface::W_iso);
    CHECK(west >= 0);
    dn::BulgeResult r = dn::bulgeSurfaceEdge(*w, west, 2, true);
    CHECK(r.geometry && r.curvatureKept);
    if (const auto* nb = ON_Brep::Cast(r.geometry.get())) {
        const ON_Surface &a = *w->m_F[0].SurfaceOf(), &b = *nb->m_F[0].SurfaceOf();
        const double u0 = a.Domain(0).Min();
        double worst = 0, worstDir = 0, worstAt = 0;
        for (int i = 0; i <= 20; ++i) {
            const double v = a.Domain(1).ParameterAt(i / 20.0);
            ON_3dVector na, nbv;
            const double ka = bendAcrossU(a, u0, v, na), kb = bendAcrossU(b, u0, v, nbv);
            worst = std::max(worst, std::abs(ka - kb) / std::max(1e-9, std::abs(ka)));
            worstDir = std::max(worstDir, 1 - na * nbv);
            worstAt = std::max(worstAt, a.PointAt(u0, v).DistanceTo(b.PointAt(u0, v)));
        }
        CHECK(worst < 1e-6 && worstDir < 1e-12 && worstAt < 1e-12 && nb->IsValid());
        // The side across from it untouched.
        const double u1 = a.Domain(0).Max();
        CHECK(a.PointAt(u1, a.Domain(1).Mid()).DistanceTo(b.PointAt(u1, b.Domain(1).Mid())) < 1e-12);
    }
    // 5: the same surface cut in two along u = middle and joined: one half's bulge along their shared edge; still one
    // polysurface joined there, the normals and the bending across the edge the same on both sides.
    dn::IsoSplit halves = dn::splitAtIsoLines(*w, 0, {dn::IsoLine{0, w->m_F[0].SurfaceOf()->Domain(0).Mid()}}, 0.001);
    CHECK(halves.pieces.size() == 2);
    if (halves.pieces.size() == 2) {
        dn::JoinBrepsResult j = dn::joinBreps({halves.pieces[0].get(), halves.pieces[1].get()}, 0.001);
        CHECK(j.breps.size() == 1);
        if (j.breps.size() == 1) {
            const ON_Brep& two = *j.breps[0];
            int shared = -1;
            for (int e = 0; e < two.m_E.Count(); ++e)
                if (two.m_E[e].m_ti.Count() == 2) shared = e;
            CHECK(shared >= 0);
            dn::BulgeResult s2 = dn::bulgeSurfaceEdge(two, shared, 1.7, true);
            CHECK(s2.geometry != nullptr);
            if (const auto* nb = ON_Brep::Cast(s2.geometry.get())) {
                CHECK(nb->m_F.Count() == 2 && nb->m_E[shared].m_ti.Count() == 2 && nb->IsValid());
                // Along the shared edge: each face's normal and its bending across (from its own side).
                double worstN = 0, worstK = 0;
                for (int i = 1; i < 20; ++i) {
                    const ON_3dPoint q = nb->m_E[shared].PointAt(nb->m_E[shared].Domain().ParameterAt(i / 20.0));
                    ON_3dVector n[2];
                    double k[2];
                    for (int f = 0; f < 2; ++f) {
                        const ON_Surface& s = *nb->m_F[f].SurfaceOf();
                        double u = 0, v = 0;
                        dn::nearestOnSurface(s, q, u, v);
                        // Across the edge is along u for both halves (they were cut at a u).
                        k[f] = bendAcrossU(s, u, v, n[f]);
                    }
                    worstN = std::max(worstN, std::acos(std::min(1.0, std::abs(n[0] * n[1]))) * 180 / ON_PI);
                    worstK = std::max(worstK, std::abs(std::abs(k[0]) - std::abs(k[1])) / std::max(1e-9, std::abs(k[1])));
                }
                CHECK(worstN < 0.01 && worstK < 1e-4);
            }
        }
    }
}

TEST(end_bulge_10_11_command)
{
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const ON_NurbsCurve c = cubic({P(0, 0), P(5, 4), P(10, 2), P(15, 7), P(20, 3), P(25, 6)});
    const auto id = doc.add(c);
    // Pick near the start, then a point 1.5 times as far along the tangent as the second control point.
    run.typed("EndBulge");
    run.input(dn::Input::pickedEdge(id, -1, P(0.5, 0.2)));
    run.input(dn::Input::picked(P(0, 0) + 1.5 * (P(5, 4) - P(0, 0))));
    CHECK(said.find("End bulge x 1.5 (tangent kept, curvature kept).") != std::string::npos);
    const auto* n = ON_NurbsCurve::Cast(doc.find(id)->geometry.get());
    CHECK(n && cv(*n, 1).DistanceTo(P(7.5, 6)) < 1e-9 && doc.objects().size() == 1);
    // One Undo.
    run.typed("Undo");
    CHECK(ON_NurbsCurve::Cast(doc.find(id)->geometry.get()) && cv(*ON_NurbsCurve::Cast(doc.find(id)->geometry.get()), 1).DistanceTo(P(5, 4)) < 1e-12);
    // A ratio typed; 0 refused; Preserve=Tangency remembered after a finished run.
    said.clear();
    run.typed("EndBulge");
    run.input(dn::Input::pickedEdge(id, -1, P(24.5, 5.8)));
    run.input(dn::Input::typed("0"));
    CHECK(said.find("must stay on the curve's side") != std::string::npos);
    run.input(dn::Input::typed("Preserve"));
    run.input(dn::Input::typed("2"));
    CHECK(said.find("End bulge x 2 (tangent kept).") != std::string::npos);
    run.typed("Undo");
    // Escape: nothing; the next run starts with Tangency (kept from the finished run, not changed by the Escape).
    said.clear();
    run.typed("EndBulge");
    run.input(dn::Input::typed("Preserve"));
    run.input(dn::Input::escape());
    run.typed("EndBulge");
    run.input(dn::Input::pickedEdge(id, -1, P(0.5, 0.2)));
    run.input(dn::Input::typed("1.5"));
    CHECK(said.find("End bulge x 1.5 (tangent kept).") != std::string::npos);
}
