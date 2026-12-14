// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39C2 (docs/commands/batch39_plan.md §39C): geometry-kernel weak spots, each measured before and after.
//   offset    OffsetSrf on freeform surfaces: the fit's largest distance from the true offset (dense samples), and a
//             thin shell's rim (OffsetSrf Solid=Yes: closed, its walls meeting the faces)
//   thicken   OffsetSubD / thicken of a whole coarse SubD: the layer's thickness over the smooth surface, not only at
//             the control points
//   seams     a SubD's NURBS form round points with 3 and 5 edges (an L cage from blocks): the angle across its seams
//   sdf       SDFToNURBS: its time, and the deviation next to a sharp corner beside a blend
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "core/Measure.h"
#include "core/OffsetSrf.h"
#include "core/Sdf.h"
#include "core/SdfNurbs.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/SurfaceQuality.h"
#include "core/SurfaceTools.h"
#include "testing.h"
#include "timing.h"

namespace {

double secondsSince(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// The nearest point of a curve (samples, then Newton steps on the parameter).
ON_3dPoint closestOnCurve(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    double best = 1e300, t = d.Min();
    for (int i = 0; i <= 400; ++i) {
        const double s = d.ParameterAt(i / 400.0);
        const double x = c.PointAt(s).DistanceTo(p);
        if (x < best) best = x, t = s;
    }
    for (int k = 0; k < 10; ++k) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const double g = (q - p) * d1, h = d1 * d1 + (q - p) * d2;
        if (!(std::abs(h) > 1e-30)) break;
        t = std::clamp(t - g / h, d.Min(), d.Max());
    }
    return c.PointAt(t);
}

// The nearest point of a surface (a grid of samples, then Gauss-Newton on the parameters).
void closestOnSurface(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    double best = 1e300;
    for (int i = 0; i <= 40; ++i)
        for (int j = 0; j <= 40; ++j) {
            const double a = du.ParameterAt(i / 40.0), b = dv.ParameterAt(j / 40.0);
            const double x = s.PointAt(a, b).DistanceTo(p);
            if (x < best) best = x, u = a, v = b;
        }
    for (int k = 0; k < 10; ++k) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        if (!s.Ev1Der(u, v, q, su, sv)) break;
        const ON_3dVector r = p - q;
        const double a = su * su, b = su * sv, c = sv * sv, e = r * su, f = r * sv;
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-30) break;
        u = std::clamp(u + (c * e - b * f) / det, du.Min(), du.Max());
        v = std::clamp(v + (a * f - b * e) / det, dv.Min(), dv.Max());
    }
}

// A bumpy cubic surface 100 x 100 (6 x 6 control points, heights up to 18).
std::unique_ptr<ON_NurbsSurface> bumpy()
{
    auto s = std::make_unique<ON_NurbsSurface>(3, false, 4, 4, 6, 6);
    for (int i = 0; i < s->KnotCount(0); ++i) s->SetKnot(0, i, std::clamp(i - 2, 0, 3));
    for (int i = 0; i < s->KnotCount(1); ++i) s->SetKnot(1, i, std::clamp(i - 2, 0, 3));
    const double h[6][6] = {{0, 4, 8, 6, 2, 0},  {3, 12, 18, 10, 4, 1}, {6, 16, -6, 2, 12, 5},
                            {4, 6, -10, -8, 14, 6}, {1, 3, 6, 10, 8, 2},  {0, 1, 2, 3, 2, 0}};
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 6; ++j) s->SetCV(i, j, ON_3dPoint(20.0 * i, 20.0 * j, h[i][j]));
    return s;
}

// A saddle z = (x^2 - y^2) / 80 over 100 x 100, as a degree-2 surface (exact).
std::unique_ptr<ON_NurbsSurface> saddle()
{
    auto s = std::make_unique<ON_NurbsSurface>(3, false, 3, 3, 3, 3);
    for (int dir = 0; dir < 2; ++dir) {
        s->SetKnot(dir, 0, 0), s->SetKnot(dir, 1, 0), s->SetKnot(dir, 2, 1), s->SetKnot(dir, 3, 1);
    }
    // Bezier of x(u) = -50 + 100 u, y(v) likewise; z quadratic: control heights from the polar form.
    const double xs[3] = {-50, 0, 50};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            // polar form of x^2: f(a, b) = a b; the middle control value is x0 * x2... for a symmetric span: -2500.
            const double x2[3] = {2500, -2500, 2500};
            s->SetCV(i, j, ON_3dPoint(xs[i], xs[j], (x2[i] - x2[j]) / 80.0));
        }
    return s;
}

// The fitted offset's largest distance from the true offset (s moved d along its normal), on an n x n grid of the
// surface's parameters: each fitted point's distance to the true offset surface, found by a few Newton steps on the
// true offset's parameters (a slip along the surface is no error).
double offsetDeviation(const ON_Surface& s, const ON_Surface& fit, double d, int n, ON_3dPoint* where = nullptr)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    auto trueAt = [&](double u, double v) { return s.PointAt(u, v) + d * s.NormalAt(u, v); };
    double worst = 0;
    for (int i = 0; i <= n; ++i)
        for (int j = 0; j <= n; ++j) {
            double u = du.ParameterAt(double(i) / n), v = dv.ParameterAt(double(j) / n);
            const ON_3dPoint q = fit.PointAt(u, v);
            // Closest point on the true offset: Gauss-Newton on (u, v) with finite-difference partials.
            for (int k = 0; k < 8; ++k) {
                const double h = 1e-6 * std::max(du.Length(), dv.Length());
                const ON_3dPoint p = trueAt(u, v);
                const ON_3dVector pu = (trueAt(std::min(u + h, du.Max()), v) - trueAt(std::max(u - h, du.Min()), v)) /
                                       (std::min(u + h, du.Max()) - std::max(u - h, du.Min()));
                const ON_3dVector pv = (trueAt(u, std::min(v + h, dv.Max())) - trueAt(u, std::max(v - h, dv.Min()))) /
                                       (std::min(v + h, dv.Max()) - std::max(v - h, dv.Min()));
                const ON_3dVector r = q - p;
                const double a = pu * pu, b = pu * pv, c = pv * pv, e = r * pu, f = r * pv;
                const double det = a * c - b * b;
                if (std::abs(det) < 1e-30) break;
                u = std::clamp(u + (c * e - b * f) / det, du.Min(), du.Max());
                v = std::clamp(v + (a * f - b * e) / det, dv.Min(), dv.Max());
            }
            const double dist = q.DistanceTo(trueAt(u, v));
            if (dist > worst) {
                worst = dist;
                if (where) *where = q;
            }
        }
    return worst;
}

}  // namespace

// OffsetSrf on freeform surfaces: the fit is checked between its points; measured here on a dense grid (60 x 60),
// each fitted point's distance to the true offset. Before: the bumpy surface offset 5 missed by 0.00504 (over tol / 2,
// 0.005); after 0.0033.
TEST(c39c2_offset_freeform_fit)
{
    const double tol = 0.01;
    struct Case {
        const char* name;
        std::unique_ptr<ON_NurbsSurface> s;
        double d;
    };
    Case cases[] = {{"bumpy 100, offset 5", bumpy(), 5}, {"bumpy 100, offset -4", bumpy(), -4}, {"saddle 100, offset 8", saddle(), 8}};
    for (Case& c : cases) {
        std::string why;
        const auto t0 = std::chrono::steady_clock::now();
        auto o = dn::offsetSurface(*c.s, c.d, tol, why);
        const double secs = secondsSince(t0);
        CHECK(o != nullptr);
        if (!o) {
            std::printf("  %s: %s\n", c.name, why.c_str());
            continue;
        }
        ON_3dPoint at;
        const double dev = offsetDeviation(*c.s, *o, c.d, 60, &at);
        const auto* n = ON_NurbsSurface::Cast(o.get());
        std::printf("  %s: largest distance from the true offset %.4g (tol/2 %.3g) at %.4g,%.4g,%.4g; %d x %d points; %.3f s\n", c.name, dev,
                    0.5 * tol, at.x, at.y, at.z, n ? n->CVCount(0) : 0, n ? n->CVCount(1) : 0, secs);
        CHECK(dev <= 0.5 * tol);
    }
}

// A thin shell from a freeform surface (OffsetSrf Solid=Yes): closed and valid, every wall meeting the faces along its
// edges. Before: the walls were fitted on their own, 0.00067 from the faces' edges (within the tolerance, joined
// loosely); now they are the faces' own edges (0).
TEST(c39c2_offset_thin_shell_rim)
{
    const double tol = 0.01;
    for (double t : {2.0, 0.5}) {
        auto s = bumpy();
        ON_Brep b;
        ON_Surface* raw = s.release();
        b.Create(raw);
        std::string why;
        const auto t0 = std::chrono::steady_clock::now();
        auto shell = dn::offsetSolid(b, 0, t, tol, why);
        const double secs = secondsSince(t0);
        CHECK(shell != nullptr);
        if (!shell) {
            std::printf("  shell %g: %s\n", t, why.c_str());
            continue;
        }
        // The edges' gaps: each edge curve against its trims' points on their faces.
        double gap = 0, worstTol = 0;
        int naked = 0;
        for (int ei = 0; ei < shell->m_E.Count(); ++ei) {
            const ON_BrepEdge& e = shell->m_E[ei];
            if (e.m_ti.Count() < 2) ++naked;
            worstTol = std::max(worstTol, e.m_tolerance);
            for (int k = 0; k < e.m_ti.Count(); ++k) {
                const ON_BrepTrim& tr = shell->m_T[e.m_ti[k]];
                const ON_Surface* fs = shell->m_F[tr.m_li >= 0 ? shell->m_L[tr.m_li].m_fi : 0].SurfaceOf();
                for (int q = 0; q <= 20; ++q) {
                    const double tt = tr.Domain().ParameterAt(q / 20.0);
                    const ON_3dPoint uv = tr.PointAt(tt);
                    const ON_3dPoint p = fs->PointAt(uv.x, uv.y);
                    gap = std::max(gap, p.DistanceTo(closestOnCurve(e, p)));
                }
            }
        }
        std::printf("  shell %g: %d faces, solid %d, valid %d, naked edges %d, largest edge gap %.3g (edge tolerance %.3g), volume %.2f "
                    "(area x t %.2f); %.2f s\n",
                    t, shell->m_F.Count(), shell->IsSolid() ? 1 : 0, shell->IsValid() ? 1 : 0, naked, gap, worstTol,
                    dn::meshVolume(*shell), t * dn::brepArea(b).value, secs);
        CHECK(shell->IsSolid() && shell->IsValid() && naked == 0);
        CHECK(gap <= 1e-6);
    }
}

namespace {

// The distance from p to a mesh's nearest triangle (each tested; triangles whose box is farther than the best so far
// skipped).
struct FineMesh {
    std::vector<ON_3dPoint> a, b, c, mid;
    std::vector<double> reach;
    explicit FineMesh(const ON_Mesh& m)
    {
        for (int f = 0; f < m.FaceCount(); ++f) {
            const ON_MeshFace& F = m.m_F[f];
            for (int t = 0; t < (F.IsQuad() ? 2 : 1); ++t) {
                const ON_3dPoint p = m.Vertex(F.vi[0]), q = m.Vertex(F.vi[t + 1]), r = m.Vertex(F.vi[t + 2]);
                a.push_back(p), b.push_back(q), c.push_back(r);
                const ON_3dPoint o = (p + q + r) / 3;
                mid.push_back(o);
                reach.push_back(std::max({o.DistanceTo(p), o.DistanceTo(q), o.DistanceTo(r)}));
            }
        }
    }
    static ON_3dPoint onTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
    {
        const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
        const double d1 = ab * ap, d2 = ac * ap;
        if (d1 <= 0 && d2 <= 0) return a;
        const ON_3dVector bp = p - b;
        const double d3 = ab * bp, d4 = ac * bp;
        if (d3 >= 0 && d4 <= d3) return b;
        const double vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
        const ON_3dVector cp = p - c;
        const double d5 = ab * cp, d6 = ac * cp;
        if (d6 >= 0 && d5 <= d6) return c;
        const double vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
        const double va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
        const double den = 1 / (va + vb + vc);
        return a + (vb * den) * ab + (vc * den) * ac;
    }
    double distance(const ON_3dPoint& p) const
    {
        double best = 1e300;
        for (size_t i = 0; i < a.size(); ++i) {
            if (p.DistanceTo(mid[i]) - reach[i] >= best) continue;
            best = std::min(best, p.DistanceTo(onTriangle(p, a[i], b[i], c[i])));
        }
        return best;
    }
};

// The layer's thickness measured finely: points of the offset's smooth surface (level 3) to the old one's level-5 mesh
// (its chords within about 0.1 % of the distances here). Gives {min, max}.
std::pair<double, double> layerFine(const ON_SubD& old, const ON_SubD& off)
{
    const FineMesh fine(dn::subdSurfaceMesh(old, 5));
    const ON_Mesh m = dn::subdSurfaceMesh(off, 3);
    double lo = 1e300, hi = 0;
    const int step = std::max(1, m.VertexCount() / 1200);
    for (int i = 0; i < m.VertexCount(); i += step) {
        const double d = fine.distance(m.Vertex(i));
        lo = std::min(lo, d), hi = std::max(hi, d);
    }
    return {lo, hi};
}

}  // namespace

// OffsetSubD (and intent thicken of a whole SubD): fitted at the control points' limit points only, a coarse box's
// offset strayed between them (before, measured finely: 2 x 2 x 2 offset 300: 276.8 to 301.4; 3 x 3 x 2 offset 400:
// 325.7 to 454.8; inwards 300: 271.2 to 300.2; after: 293.6 to 304.4, 391.6 to 406.8, 296.6 to 305.1). Measured here over the offset smooth surface against a fine mesh of the old one; the
// old way (limit points only) is made here too for the comparison.
TEST(c39c2_subd_offset_even)
{
    struct Case {
        const char* cage;
        double d;
    };
    for (const Case c : {Case{"2x2x2", 300}, Case{"3x3x2", 400}, Case{"2x2x2", -300}}) {
        std::unique_ptr<ON_SubD> cage;
        if (std::string(c.cage) == "2x2x2") {
            cage = dn::subdOfNet(dn::blocksNet({dn::Block{false, ON_BoundingBox(ON_3dPoint(-3000, -3000, 0), ON_3dPoint(3000, 3000, 4000))}}, 2));
        } else {
            cage = dn::subdOfNet(dn::blocksNet({dn::Block{false, ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(12000, 9000, 6000))}}, 3));
        }
        CHECK(cage != nullptr);
        if (!cage) continue;
        const double a = std::abs(c.d);
        // The old way: the limit points only.
        {
            dn::SubDNet net = dn::subdNet(*cage);
            const dn::LimitPoints L = dn::limitPoints(*cage);
            std::vector<ON_3dPoint> target(net.pts.size());
            for (size_t i = 0; i < net.pts.size(); ++i) target[i] = L.p[i] + c.d * L.n[i], net.pts[i] += c.d * L.n[i];
            dn::fitLimitPoints(net, target, std::vector<char>(net.pts.size(), 1), 80, 1e-4);
            auto off = dn::subdOfNet(net, cage.get());
            if (off) {
                const auto [lo, hi] = layerFine(*cage, *off);
                std::printf("  %s offset %g, limit points only (before): %.1f to %.1f, within %.2f %%\n", c.cage, c.d, lo, hi,
                            100 * std::max(std::abs(lo - a), std::abs(hi - a)) / a);
            }
        }
        // OffsetSubD (the cage kept), then intent thicken's way (a small cage subdivided once when still uneven).
        for (const bool refine : {false, true}) {
            dn::OffsetMeasure m;
            std::string why;
            const testing::Stopwatch clock;
            auto off = dn::subdOffsetTrue(*cage, c.d, false, &m, &why, refine);
            const double secs = clock.wall();
            CHECK(off != nullptr);
            if (!off) continue;
            const auto [lo, hi] = layerFine(*cage, *off);
            const double spread = std::max(std::abs(lo - a), std::abs(hi - a)) / a;
            std::printf("  %s cage (%zu points) offset %g%s: says %s; measured finely %.1f to %.1f, within %.2f %%; %d faces; %.2f s %s\n", c.cage,
                        dn::subdNet(*cage).pts.size(), c.d, refine ? " (may refine)" : "", m.text().c_str(), lo, hi, 100 * spread,
                        off->FaceCount(), secs, why.c_str());
            CHECK(spread < (refine ? 0.025 : 0.08));
            CHECK(off->FaceCount() == (refine ? 4 : 1) * cage->FaceCount());
            // 2026-11-25: the refined runs take 13 s on an idle machine and over 15 s while others build; the limit catches a
            // runaway, not a few seconds of load. Card 75D: the work's own time against the idle limit stretched by the load.
            CHECK(clock.within(refine ? 45 : 15, c.cage));
        }
    }
}

// A SubD's NURBS form round its extraordinary points: an L of two blocks (points with 3 and 5 edges). Before: 2 G0
// seams, worst 2.2 deg (segments 2) and 1.88 deg (segments 3), next to the points; after 0 G0, 0.43 and 0.42 deg.
TEST(c39c2_subd_nurbs_l_cage)
{
    std::vector<dn::Block> blocks(2);
    blocks[0].box = ON_BoundingBox(ON_3dPoint(0, 0, 0), ON_3dPoint(16000, 6000, 5000));
    blocks[1].box = ON_BoundingBox(ON_3dPoint(0, 6000, 0), ON_3dPoint(6000, 14000, 5000));
    std::string why;
    for (int seg : {2, 3}) {
        const dn::SubDNet net = dn::blocksNet(blocks, seg, &why);
        auto cage = dn::subdOfNet(net, nullptr, &why);
        CHECK(cage != nullptr);
        if (!cage) continue;
        std::shared_ptr<const ON_Geometry> g(cage.release());
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SubDNurbsContinuity c = dn::subdNurbsContinuity(g, 0.001);
        std::printf("  L cage (segments %d): %s (%.2f s)\n", seg, c.text().c_str(), secondsSince(t0));
        if (std::getenv("DN_39C2_SEAMS")) {
            auto b = dn::subdToBrep(*ON_SubD::Cast(g.get()), 0.001);
            dn::QualityLimits lim;
            lim.distance = 0.01;
            lim.size = b->BoundingBox().Diagonal().Length();
            auto qs = dn::polysurfaceSeams(*b, lim, 10);
            std::sort(qs.begin(), qs.end(), [](const auto& x, const auto& y) { return x.angle > y.angle; });
            for (size_t k = 0; k < std::min<size_t>(6, qs.size()); ++k) {
                const ON_BrepEdge& e = b->m_E[qs[k].edge];
                std::printf("    seam %d: %.3f deg at %.0f,%.0f,%.0f; ends %.0f,%.0f,%.0f / %.0f,%.0f,%.0f; profile:", qs[k].edge, qs[k].angle, qs[k].angleAt.x,
                            qs[k].angleAt.y, qs[k].angleAt.z, e.PointAtStart().x, e.PointAtStart().y, e.PointAtStart().z, e.PointAtEnd().x,
                            e.PointAtEnd().y, e.PointAtEnd().z);
                for (int q = 0; q <= 16; ++q) {
                    const ON_3dPoint p = e.PointAt(e.Domain().ParameterAt(q / 16.0));
                    ON_3dVector n[2];
                    for (int side = 0; side < 2 && side < e.m_ti.Count(); ++side) {
                        const ON_BrepFace* f = b->m_T[e.m_ti[side]].Face();
                        double u, v;
                        closestOnSurface(*f, p, u, v);
                        n[side] = f->NormalAt(u, v);
                        if (f->m_bRev) n[side] = -n[side];
                    }
                    std::printf(" %.2f", std::acos(std::clamp(std::abs(n[0] * n[1]), -1.0, 1.0)) * 180 / ON_PI);
                }
                std::printf("\n");
            }
        }
        CHECK(c.measured && c.g0 == 0 && c.gap == 0 && c.worstAngle < 1.0);
    }
}

namespace {

dn::SdfNode part39(dn::SdfShape s, ON_3dVector size, ON_3dVector at = ON_3dVector(0, 0, 0))
{
    dn::SdfNode n;
    n.shape = s;
    n.size = size;
    n.xform = ON_Xform::TranslationTransformation(at);
    return n;
}

}  // namespace

// SDFToNURBS: the 20 box with a ball blended on its top (37C's example) and a sphere: time, and the deviation (the
// box's corners beside the blend were the worst: 0.80). Before: 22-24 s for the box, its three ways one after another,
// max 0.80; now four ways at the same time (the fourth: no hard edges, twice the quads): about 15 s, max 0.49.
TEST(c39c2_sdf_to_nurbs)
{
    struct Case {
        const char* name;
        dn::SdfTree t;
        int quads;
    };
    std::vector<Case> cases;
    {
        dn::SdfTree t;
        t.root.children.push_back(part39(dn::SdfShape::Box, ON_3dVector(20, 20, 20)));
        dn::SdfNode b = part39(dn::SdfShape::Sphere, ON_3dVector(8, 8, 8), ON_3dVector(0, 0, 10));
        b.blend = 3;
        t.root.children.push_back(b);
        cases.push_back({"box + ball (blend 3)", t, 500});
    }
    {
        dn::SdfTree t;
        t.root.children.push_back(part39(dn::SdfShape::Sphere, ON_3dVector(10, 10, 10)));
        cases.push_back({"sphere r10", t, 200});
    }
    for (const Case& c : cases) {
        dn::SdfObject o{c.t, ON_Xform::IdentityTransformation};
        dn::SdfNurbsSettings s;
        s.quads = c.quads;
        const auto t0 = std::chrono::steady_clock::now();
        const dn::SdfNurbsResult r = dn::sdfToNurbs(o, s, 0.001);
        const double secs = secondsSince(t0);
        CHECK(r.brep != nullptr);
        if (!r.brep) {
            std::printf("  %s: %s\n", c.name, r.why.c_str());
            continue;
        }
        std::printf("  %s: %d faces, %s; at %.3g,%.3g,%.3g; %.2f s, %d ways\n    %s\n", c.name, r.faces, r.text().c_str(), r.deviation.at.x,
                    r.deviation.at.y, r.deviation.at.z, secs, r.tries, r.log.c_str());
        CHECK(r.brep->IsSolid());
        CHECK(r.deviation.max < (c.quads == 500 ? 0.65 : 0.05));
    }
}
