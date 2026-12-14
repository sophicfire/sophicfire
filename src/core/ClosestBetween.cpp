// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ClosestBetween.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <cmath>
#include <limits>

#include "core/CurveMath.h"
#include "core/PointsFromObjects.h"
#include "core/SplitIso.h"
#include "core/SurfaceIntersect.h"

namespace dn {

namespace {

bool supported(const ON_Geometry& g)
{
    return ON_Point::Cast(&g) || ON_PointCloud::Cast(&g) || ON_Mesh::Cast(&g) || ON_Curve::Cast(&g) ||
           ON_Surface::Cast(&g) || ON_Brep::Cast(&g);
}

// Every `stride`-th point so that about `cap` are left.
std::vector<ON_3dPoint> thinned(std::vector<ON_3dPoint> pts, size_t cap)
{
    if (pts.size() <= cap || cap == 0) return pts;
    const size_t stride = (pts.size() + cap - 1) / cap;
    std::vector<ON_3dPoint> out;
    for (size_t i = 0; i < pts.size(); i += stride) out.push_back(pts[i]);
    return out;
}

void sampleCurve(const ON_Curve& c, int perSpan, std::vector<ON_3dPoint>& out)
{
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> knots(size_t(spans) + 1);
    if (!c.GetSpanVector(knots.data())) {
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= spans; ++i) knots[size_t(i)] = d.ParameterAt(double(i) / spans);
    }
    for (int s = 0; s < spans; ++s)
        for (int k = 0; k < perSpan; ++k)
            out.push_back(c.PointAt(knots[size_t(s)] + (knots[size_t(s) + 1] - knots[size_t(s)]) * k / perSpan));
    out.push_back(c.PointAtEnd());
}

void sampleSurface(const ON_Surface& s, const ON_BrepFace* trimmedFace, std::vector<ON_3dPoint>& out)
{
    const int nu = std::clamp(s.SpanCount(0) * 4 + 1, 9, 40), nv = std::clamp(s.SpanCount(1) * 4 + 1, 9, 40);
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            const double u = du.ParameterAt(double(i) / (nu - 1)), v = dv.ParameterAt(double(j) / (nv - 1));
            if (trimmedFace && !insideTrims(*trimmedFace, u, v)) continue;
            out.push_back(s.PointAt(u, v));
        }
}

double diagonal(const ON_Geometry& g)
{
    const ON_BoundingBox bb = g.BoundingBox();
    return bb.IsValid() ? bb.Diagonal().Length() : 0.0;
}

bool project(const ON_Geometry& g, const ON_3dPoint& p, ON_3dPoint& q) { return closestPointOn(g, p, q); }

// Newton steps on half the squared distance between two curves, each step halved until the distance drops.
void polishCurves(const ON_Curve& ca, const ON_Curve& cb, ON_3dPoint& pa, ON_3dPoint& pb)
{
    double s = closestParameter(ca, pa), t = closestParameter(cb, pb);
    const ON_Interval da = ca.Domain(), db = cb.Domain();
    double d = ca.PointAt(s).DistanceTo(cb.PointAt(t));
    for (int it = 0; it < 50; ++it) {
        ON_3dPoint P, Q;
        ON_3dVector P1, P2, Q1, Q2;
        if (!ca.Ev2Der(s, P, P1, P2) || !cb.Ev2Der(t, Q, Q1, Q2)) break;
        const ON_3dVector f = P - Q;
        const double gs = f * P1, gt = -(f * Q1);
        const double hss = P1 * P1 + f * P2, htt = Q1 * Q1 - f * Q2, hst = -(P1 * Q1);
        const double det = hss * htt - hst * hst;
        if (!(hss > 0) || !(det > 1e-14 * (P1 * P1) * (Q1 * Q1))) break;  // flat or parallel: nothing better
        double ds = -(htt * gs - hst * gt) / det, dt = -(hss * gt - hst * gs) / det;
        // Near the answer the distance hardly changes while the points still move (it is flat there): a step that
        // does not make it worse is taken, and the steps stop when they no longer move the parameters.
        bool better = false;
        for (int h = 0; h < 30 && !better; ++h, ds *= 0.5, dt *= 0.5) {
            const double s2 = std::clamp(s + ds, da.Min(), da.Max()), t2 = std::clamp(t + dt, db.Min(), db.Max());
            const double d2 = ca.PointAt(s2).DistanceTo(cb.PointAt(t2));
            if (d2 <= d + 1e-14 * (1 + d)) {
                better = true;
                const bool done = std::fabs(s2 - s) <= 1e-15 * (1 + da.Length()) && std::fabs(t2 - t) <= 1e-15 * (1 + db.Length());
                s = s2;
                t = t2;
                d = std::min(d, d2);
                if (done) it = 50;
            }
        }
        if (!better) break;
    }
    const ON_3dPoint a = ca.PointAt(s), b = cb.PointAt(t);
    if (a.DistanceTo(b) <= pa.DistanceTo(pb) + 1e-14 * (1 + pa.DistanceTo(pb))) {
        pa = a;
        pb = b;
    }
}

// From a point of `a`: project onto `b`, back onto `a`, and so on while the distance drops.
using Clock = std::chrono::steady_clock;

double alternate(const ON_Geometry& a, const ON_Geometry& b, ON_3dPoint& pa, ON_3dPoint& pb, const std::optional<Clock::time_point>& until, bool& cut)
{
    if (!project(b, pa, pb)) return std::numeric_limits<double>::infinity();
    double d = pa.DistanceTo(pb);
    for (int it = 0; it < 2000 && d > 0; ++it) {
        if (until && Clock::now() > *until) {  // card CODEGEN2: the time limit
            cut = true;
            break;
        }
        ON_3dPoint a2, b2;
        if (!project(a, pb, a2) || !project(b, a2, b2)) break;
        const double d2 = a2.DistanceTo(b2);
        if (!(d2 < d)) break;
        pa = a2;
        pb = b2;
        const bool stalled = d - d2 <= 1e-15 * (1 + d);
        d = d2;
        if (stalled) break;
    }
    return d;
}

// Whether points of `a` other than `pa` lie just as far from `b`: of the samples nearest `b`, any far from `pa`
// whose own distance to `b` equals `d`.
bool sameAlongStretch(const ON_Geometry& a, const std::vector<ON_3dPoint>& as, const std::vector<double>& nearestOf,
                      const ON_Geometry& b, const ON_3dPoint& pa, double d)
{
    std::vector<size_t> order(as.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    const size_t k = std::min<size_t>(24, order.size());
    std::partial_sort(order.begin(), order.begin() + long(k), order.end(),
                      [&](size_t x, size_t y) { return nearestOf[x] < nearestOf[y]; });
    const double apart = 1e-4 * (1 + diagonal(a));
    for (size_t n = 0; n < k; ++n) {
        const ON_3dPoint& p = as[order[n]];
        if (p.DistanceTo(pa) <= apart) continue;
        ON_3dPoint q;
        if (project(b, p, q) && std::fabs(p.DistanceTo(q) - d) <= 1e-7 * (1 + d)) return true;
    }
    return false;
}

}  // namespace

std::vector<ON_3dPoint> spreadPoints(const ON_Geometry& g, size_t cap)
{
    std::vector<ON_3dPoint> out;
    if (const auto* p = ON_Point::Cast(&g)) {
        out.push_back(p->point);
    } else if (const auto* pc = ON_PointCloud::Cast(&g)) {
        for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        for (int i = 0; i < m->VertexCount(); ++i) out.push_back(m->Vertex(i));
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            const int n = F.IsQuad() ? 4 : 3;
            ON_3dVector c(0, 0, 0);
            for (int k = 0; k < n; ++k) c += ON_3dVector(m->Vertex(F.vi[k]));
            out.push_back(ON_3dPoint(c / n));
        }
    } else if (const auto* c = ON_Curve::Cast(&g)) {
        sampleCurve(*c, 16, out);
    } else if (const auto* s = ON_Surface::Cast(&g)) {
        sampleSurface(*s, nullptr, out);
    } else if (const auto* b = ON_Brep::Cast(&g)) {
        for (int fi = 0; fi < b->m_F.Count(); ++fi)
            if (const ON_Surface* s = b->m_F[fi].SurfaceOf())
                sampleSurface(*s, b->FaceIsSurface(fi) ? nullptr : &b->m_F[fi], out);
        for (int ei = 0; ei < b->m_E.Count(); ++ei) sampleCurve(b->m_E[ei], 8, out);
    }
    return thinned(std::move(out), cap);
}

bool closestBetween(const ON_Geometry& a, const ON_Geometry& b, double tol, ClosestPair& out, double seconds)
{
    if (!supported(a) || !supported(b)) return false;
    std::optional<Clock::time_point> until;
    if (seconds > 0) until = Clock::now() + std::chrono::microseconds(std::int64_t(seconds * 1e6));
    bool cut = false;
    const std::vector<ON_3dPoint> as = spreadPoints(a), bs = spreadPoints(b);
    if (as.empty() || bs.empty()) return false;

    // Each sample's nearest sample on the other side; the best few pairs start the search.
    std::vector<double> nearA(as.size(), std::numeric_limits<double>::infinity());
    std::vector<double> nearB(bs.size(), std::numeric_limits<double>::infinity());
    std::vector<size_t> bestB(as.size(), 0);
    for (size_t i = 0; i < as.size(); ++i)
        for (size_t j = 0; j < bs.size(); ++j) {
            const double d = as[i].DistanceTo(bs[j]);
            if (d < nearA[i]) {
                nearA[i] = d;
                bestB[i] = j;
            }
            nearB[j] = std::min(nearB[j], d);
        }
    std::vector<size_t> seeds(as.size());
    for (size_t i = 0; i < seeds.size(); ++i) seeds[i] = i;
    const size_t k = std::min<size_t>(8, seeds.size());
    std::partial_sort(seeds.begin(), seeds.begin() + long(k), seeds.end(),
                      [&](size_t x, size_t y) { return nearA[x] < nearA[y]; });

    const ON_Curve* ca = ON_Curve::Cast(&a);
    const ON_Curve* cb = ON_Curve::Cast(&b);
    double best = std::numeric_limits<double>::infinity();
    for (size_t n = 0; n < k; ++n) {
        if (n > 0 && until && Clock::now() > *until) {
            cut = true;
            break;
        }
        ON_3dPoint pa = as[seeds[n]], pb = bs[bestB[seeds[n]]];
        double d = alternate(a, b, pa, pb, until, cut);
        if (ca && cb && d > 0) {
            polishCurves(*ca, *cb, pa, pb);
            d = pa.DistanceTo(pb);
        }
        if (d < best) {
            best = d;
            out.a = pa;
            out.b = pb;
        }
    }
    if (!(best < std::numeric_limits<double>::infinity())) return false;
    out.distance = best;
    out.touching = false;
    out.stretch = false;
    out.cut = cut;

    // Where curves meet curves or polysurfaces, they touch even if the search stopped short of it.
    if (best > tol) {
        std::vector<ON_3dPoint> hits;
        const ON_Brep* ba = ON_Brep::Cast(&a);
        const ON_Brep* bb = ON_Brep::Cast(&b);
        if (ca && cb) {
            for (const CurveHit& h : intersectCurves(*ca, *cb, tol)) hits.push_back(h.point);
        } else if (ca && bb) {
            hits = intersectCurveBrep(*ca, *bb, tol);
        } else if (ba && cb) {
            hits = intersectCurveBrep(*cb, *ba, tol);
        }
        if (!hits.empty()) {
            out.a = out.b = hits.front();
            out.distance = 0;
            out.touching = true;
            return true;
        }
    }
    if (best <= tol) {
        out.touching = true;
        out.b = out.a;
        out.distance = 0;
        return true;
    }
    if (!cut) out.stretch = sameAlongStretch(a, as, nearA, b, out.a, best) || sameAlongStretch(b, bs, nearB, a, out.b, best);
    return true;
}

}  // namespace dn
