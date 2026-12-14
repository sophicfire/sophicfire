// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShrinkTrimmedSrf, ShrinkTrimmedSrfToEdge (docs/commands/shrink_trimmed_srf.md, section 5).
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "core/CommandRunner.h"
#include "core/Measure.h"
#include "core/ShrinkSrf.h"
#include "core/SplitBrep.h"
#include "testing.h"

namespace {

ON_3dPoint P(double x, double y, double z = 0) { return ON_3dPoint(x, y, z); }

// A 20 x 20 surface, nu x nv cubic control points, parameters 0..1 both ways, slightly curved (z = x y / 100).
std::unique_ptr<ON_Brep> sheet(int nu = 13, int nv = 13)
{
    auto s = new ON_NurbsSurface(3, false, 4, 4, nu, nv);
    ON_MakeClampedUniformKnotVector(4, nu, s->m_knot[0], 1.0);
    ON_MakeClampedUniformKnotVector(4, nv, s->m_knot[1], 1.0);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const double x = 20.0 * i / (nu - 1), y = 20.0 * j / (nv - 1);
            s->SetCV(i, j, P(x, y, x * y / 100));
        }
    s->SetDomain(0, 0, 1);
    s->SetDomain(1, 0, 1);
    auto b = std::make_unique<ON_Brep>();
    ON_Surface* srf = s;
    b->Create(srf);
    return b;
}

// The brep cut along a polyline given in (u, v) (its points on the surface for the 3D curve).
std::unique_ptr<ON_Brep> cut(const ON_Brep& b, const std::vector<std::pair<double, double>>& uvs, int face = 0)
{
    const ON_Surface* s = b.m_F[face].SurfaceOf();
    ON_3dPointArray a2, a3;
    for (const auto& [u, v] : uvs) a2.Append(ON_3dPoint(u, v, 0)), a3.Append(s->PointAt(u, v));
    ON_PolylineCurve uv(a2), c3(a3);
    dn::SplitResult r = dn::splitFaces(b, {dn::FaceCurve{face, &uv, &c3}}, 0.001);
    return std::move(r.brep);
}

// The face of `b` whose trims stay inside u in [u0, u1] (and v in [v0, v1]), as a brep of its own.
std::unique_ptr<ON_Brep> faceWithin(const ON_Brep& b, double u0, double u1, double v0, double v1)
{
    for (int f = 0; f < b.m_F.Count(); ++f) {
        ON_BoundingBox box;
        for (int li = 0; li < b.m_F[f].m_li.Count(); ++li) {
            const ON_BrepLoop& l = b.m_L[b.m_F[f].m_li[li]];
            for (int k = 0; k < l.m_ti.Count(); ++k) b.m_T[l.m_ti[k]].TrimCurveOf()->GetBoundingBox(box, true);
        }
        if (box.m_min.x >= u0 - 1e-9 && box.m_max.x <= u1 + 1e-9 && box.m_min.y >= v0 - 1e-9 && box.m_max.y <= v1 + 1e-9)
            return std::unique_ptr<ON_Brep>(b.DuplicateFace(f, false));
    }
    return nullptr;
}

double area(const ON_Brep& b) { return dn::brepAreaProperties(b).size; }

}  // namespace

TEST(shrink_1_4)
{
    // 1, 2: the middle (u 0.35..0.6, v 0.35..0.6) cut out of a 10 x 10-span surface.
    const auto whole = cut(*sheet(), {{0.35, 0.35}, {0.6, 0.35}, {0.6, 0.6}, {0.35, 0.6}, {0.35, 0.35}});
    CHECK(whole != nullptr);
    if (!whole) return;
    const auto middle = faceWithin(*whole, 0.35, 0.6, 0.35, 0.6);
    CHECK(middle != nullptr);
    if (!middle) return;
    dn::ShrinkResult a = dn::shrinkTrimmedFaces(*middle, false);
    CHECK(a.brep && a.brep->IsValid() && a.faces == 1 && a.before == 169 && a.after < 100);
    if (a.brep) {
        const ON_Surface* s = a.brep->m_F[0].SurfaceOf();
        CHECK(std::abs(s->Domain(0).Min() - 0.3) < 1e-9 && std::abs(s->Domain(0).Max() - 0.6) < 1e-9);  // the knots outside
        CHECK(std::abs(area(*a.brep) - area(*middle)) < 1e-6 * area(*middle));
    }
    dn::ShrinkResult e = dn::shrinkTrimmedFaces(*middle, true);
    CHECK(e.brep && e.brep->IsValid());
    if (e.brep) {
        const ON_Surface* s = e.brep->m_F[0].SurfaceOf();
        CHECK(std::abs(s->Domain(0).Min() - 0.35) < 1e-9 && std::abs(s->Domain(1).Max() - 0.6) < 1e-9);  // right on the trims
        CHECK(std::abs(area(*e.brep) - area(*middle)) < 1e-6 * area(*middle));
    }
    // 3: cut straight along u = 0.5 (a line of the surface), ToEdge: the half kept is all the surface there is.
    const auto halves = cut(*sheet(), {{0.5, 0}, {0.5, 1}});
    CHECK(halves && halves->m_F.Count() == 2);
    if (halves) {
        const auto left = faceWithin(*halves, 0, 0.5, 0, 1);
        CHECK(left != nullptr);
        if (left) {
            dn::ShrinkResult h = dn::shrinkTrimmedFaces(*left, true);
            CHECK(h.brep && h.brep->IsValid());
            if (h.brep) {
                const ON_Surface* s = h.brep->m_F[0].SurfaceOf();
                CHECK(std::abs(s->Domain(0).Max() - 0.5) < 1e-9 && std::abs(area(*h.brep) - area(*left)) < 1e-6 * area(*left));
            }
        }
        // 5: the two halves together (a polysurface): each shrinks, still joined, the same area.
        dn::ShrinkResult both = dn::shrinkTrimmedFaces(*halves, true);
        CHECK(both.brep && both.brep->IsValid() && both.faces == 2 && both.brep->m_F.Count() == 2);
        if (both.brep) CHECK(std::abs(area(*both.brep) - area(*halves)) < 1e-6 * area(*halves));
    }
    // 4: an untrimmed surface: nothing.
    CHECK(!dn::shrinkTrimmedFaces(*sheet(), false).brep);
}

TEST(shrink_6_8)
{
    // 6: half a cylinder (cut along two lines across its round direction): opened up, the same shape.
    ON_Cylinder cyl(ON_Circle(ON_Plane::World_xy, 10), 20);
    ON_NurbsSurface ns;
    cyl.GetNurbForm(ns);
    auto cb = std::make_unique<ON_Brep>();
    ON_Surface* cs = new ON_NurbsSurface(ns);
    cb->Create(cs);
    const ON_Interval du = cb->m_F[0].SurfaceOf()->Domain(0), dv = cb->m_F[0].SurfaceOf()->Domain(1);
    const double a = du.ParameterAt(0.25), c = du.ParameterAt(0.75);
    auto once = cut(*cb, {{a, dv.Min()}, {a, dv.Max()}});
    auto twice = once ? cut(*once, {{c, dv.Min()}, {c, dv.Max()}}, once->m_F.Count() - 1) : nullptr;
    CHECK(twice != nullptr);
    if (twice) {
        const auto half = faceWithin(*twice, a, c, dv.Min(), dv.Max());
        CHECK(half != nullptr);
        if (half) {
            dn::ShrinkResult h = dn::shrinkTrimmedFaces(*half, true);
            CHECK(h.brep && h.brep->IsValid());
            if (h.brep) {
                const ON_Surface* s = h.brep->m_F[0].SurfaceOf();
                CHECK(!s->IsClosed(0) && std::abs(area(*h.brep) - area(*half)) < 1e-6 * area(*half));
            }
        }
    }
    // 8: the command: shrinks, says how many points; Undo in one step; nothing to shrink said.
    dn::Document doc;
    dn::CommandRunner run(doc);
    std::string said;
    run.onMessage([&](const std::string& m) { said += m + "\n"; });
    const auto whole = cut(*sheet(), {{0.35, 0.35}, {0.6, 0.35}, {0.6, 0.6}, {0.35, 0.6}, {0.35, 0.35}});
    const auto id = doc.add(*whole);
    doc.setSelection({id});
    run.typed("ShrinkTrimmedSrf");
    CHECK(said.find("1 face shrunk (control points 169 -> ") != std::string::npos);  // the outer ring uses it all
    run.typed("Undo");
    CHECK(ON_Brep::Cast(doc.find(id)->geometry.get())->m_F[1].SurfaceOf()->Domain(0).Length() > 0.99 ||
          ON_Brep::Cast(doc.find(id)->geometry.get())->m_F[0].SurfaceOf()->Domain(0).Length() > 0.99);
    const auto plain = doc.add(*sheet());
    doc.setSelection({plain});
    run.typed("ShrinkTrimmedSrfToEdge");
    CHECK(said.find("Nothing to shrink.") != std::string::npos);
}
