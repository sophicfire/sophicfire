// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FinRibbon.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Loft.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The surface normal at the point of the brep nearest p (face `face`, or the nearest face), as the face shows it.
ON_3dVector normalNear(const ON_Brep& b, int face, const ON_3dPoint& p, double* gap)
{
    int best = face;
    double bu = 0, bv = 0, bd = 1e300;
    for (int f = 0; f < b.m_F.Count(); ++f) {
        if (face >= 0 && f != face) continue;
        const ON_Surface* s = b.m_F[f].SurfaceOf();
        if (!s) continue;
        double u = 0, v = 0;
        nearestOnSurface(*s, p, u, v);
        // Polished by Newton: the normal is multiplied by the fin's height, so a rough foot shows as a wobble.
        const double d = nearestOnSurfaceSeeded(*s, p, u, v);
        if (d < bd) bd = d, bu = u, bv = v, best = f;
    }
    if (best < 0) return ON_3dVector::ZeroVector;
    if (gap) *gap = bd;
    ON_3dVector n = b.m_F[best].SurfaceOf()->NormalAt(bu, bv);
    if (b.m_F[best].m_bRev) n = -n;
    n.Unitize();
    return n;
}

// A cubic curve with these knots (openNURBS layout: degree-fold at each end) fitted to the samples (pts[i] at ts[i]) by
// least squares, the first and last samples held exactly. Null when the knots cannot carry the samples.
std::unique_ptr<ON_NurbsCurve> fitWithKnots(const std::vector<double>& ts, const std::vector<ON_3dPoint>& pts,
                                            const std::vector<double>& knots)
{
    const int order = 4, n = int(knots.size()) - order + 2;  // control points
    if (n < order || int(ts.size()) < n) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, order, n);
    for (size_t i = 0; i < knots.size(); ++i) c->SetKnot(int(i), knots[i]);
    std::vector<double> A(size_t(n) * size_t(n), 0.0);
    std::vector<ON_3dVector> B(size_t(n), ON_3dVector::ZeroVector);
    double N[16];
    for (size_t s = 0; s < ts.size(); ++s) {
        const int span = ON_NurbsSpanIndex(order, n, c->Knot(), ts[s], 0, 0);
        ON_EvaluateNurbsBasis(order, c->Knot() + span, ts[s], N);
        const double w = (s == 0 || s + 1 == ts.size()) ? 1e8 : 1.0;
        for (int a = 0; a < order; ++a) {
            for (int b = 0; b < order; ++b) A[size_t((span + a) * n + span + b)] += w * N[a] * N[b];
            B[size_t(span + a)] += w * N[a] * ON_3dVector(pts[s]);
        }
    }
    // Elimination with pivoting (a few hundred unknowns at most).
    for (int col = 0; col < n; ++col) {
        int piv = col;
        for (int r = col + 1; r < n; ++r)
            if (std::abs(A[size_t(r * n + col)]) > std::abs(A[size_t(piv * n + col)])) piv = r;
        if (std::abs(A[size_t(piv * n + col)]) < 1e-300) return nullptr;
        if (piv != col) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(col * n + k)], A[size_t(piv * n + k)]);
            std::swap(B[size_t(col)], B[size_t(piv)]);
        }
        for (int r = col + 1; r < n; ++r) {
            const double f = A[size_t(r * n + col)] / A[size_t(col * n + col)];
            if (f == 0) continue;
            for (int k = col; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(col * n + k)];
            B[size_t(r)] -= f * B[size_t(col)];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        ON_3dVector v = B[size_t(r)];
        for (int k = r + 1; k < n; ++k) v -= A[size_t(r * n + k)] * B[size_t(k)];
        B[size_t(r)] = v / A[size_t(r * n + r)];
    }
    for (int i = 0; i < n; ++i) c->SetCV(i, ON_3dPoint(B[size_t(i)]));
    return c->IsValid() ? std::move(c) : nullptr;
}

}  // namespace

StripResult finSurface(const ON_Curve& c, const ON_Brep& b, int face, double d, bool bothSides, bool flip, double tol)
{
    StripResult r;
    if (!(std::abs(d) > tol)) {
        r.why = "The distance is too small.";
        return r;
    }
    const double sign = flip ? -1.0 : 1.0;
    const ON_Interval dom = c.Domain();
    ON_NurbsCurve base;
    if (!c.GetNurbForm(base)) {
        r.why = "That curve could not be used.";
        return r;
    }
    // The curve's own span breaks (so the outer edge runs on the same parameters), each split `per` ways.
    const int spans = std::max(1, base.SpanCount());
    std::vector<double> knots(size_t(spans + 1));
    base.GetSpanVector(knots.data());
    double farthest = 0;
    auto at = [&](double t, double dist) {
        double gap = 0;
        const ON_3dPoint p = c.PointAt(t);
        const ON_3dVector n = normalNear(b, face, p, &gap);
        farthest = std::max(farthest, gap);
        return ON_3dPoint(p + dist * n);
    };
    // The outer edge on the curve's own span breaks, each split `per` ways (1, 2, 4, ... 16): the fewest that fit it
    // within tol. Where the surface bends more tightly than the fin is high (on the inside of the bend) the edge folds
    // over itself and no smooth curve fits it: then the finest is kept and the fold is said.
    bool folds = false;
    double misfit = 0;
    auto edge = [&](double dist) -> std::unique_ptr<ON_NurbsCurve> {
        std::unique_ptr<ON_NurbsCurve> last;
        double lastWorst = 0;
        for (int per = 1; per <= 16; per *= 2) {
            // Knots: the curve's own breaks doubled (the surface under it may bend less smoothly there: the edge may
            // too), each span split `per` ways with single knots.
            std::vector<double> kv = {knots.front(), knots.front(), knots.front()};
            for (int k = 0; k < spans; ++k) {
                if (k > 0) kv.push_back(knots[size_t(k)]), kv.push_back(knots[size_t(k)]);
                for (int i = 1; i < per; ++i) kv.push_back(knots[size_t(k)] + (knots[size_t(k + 1)] - knots[size_t(k)]) * i / per);
            }
            for (int i = 0; i < 3; ++i) kv.push_back(knots.back());
            std::vector<double> ts;
            std::vector<ON_3dPoint> pts;
            const int samples = std::max(64, 6 * int(kv.size()));
            for (int i = 0; i <= samples; ++i) {
                const double t = dom.ParameterAt(double(i) / samples);
                ts.push_back(t);
                pts.push_back(at(t, dist));
            }
            auto f = fitWithKnots(ts, pts, kv);
            if (!f) continue;
            double worst = 0;
            for (int i = 0; i < samples; ++i) {
                const double t = dom.ParameterAt((i + 0.5) / samples);
                worst = std::max(worst, f->PointAt(t).DistanceTo(at(t, dist)));
            }
            if (worst <= tol) return f;
            last = std::move(f);
            lastWorst = worst;
        }
        // Not within tol: a fold (the edge running backwards against the curve somewhere)?
        for (int i = 0; i < 400; ++i) {
            const double t0 = dom.ParameterAt(i / 400.0), t1 = dom.ParameterAt((i + 1) / 400.0);
            if ((at(t1, dist) - at(t0, dist)) * (c.PointAt(t1) - c.PointAt(t0)) < 0) folds = true;
        }
        misfit = std::max(misfit, lastWorst);
        return last;
    };
    auto outer = edge(sign * d);
    if (!outer) {
        r.why = "The fin's edge could not be fitted.";
        return r;
    }
    std::vector<const ON_Curve*> sections;
    std::unique_ptr<ON_NurbsCurve> inner;
    if (bothSides) {
        inner = edge(-sign * d);
        if (!inner) {
            r.why = "The fin's edge could not be fitted.";
            return r;
        }
        sections = {inner.get(), &base, outer.get()};
    } else {
        sections = {&base, outer.get()};
    }
    LoftResult loft = loftCurves(sections, LoftStyle::Straight, false, tol);
    if (!loft.brep) {
        r.why = loft.error.empty() ? "The fin could not be made." : loft.error;
        return r;
    }
    r.brep = std::move(loft.brep);
    char buf[200];
    if (folds) {
        std::snprintf(buf, sizeof buf,
                      "The fin folds over itself where the surface bends more tightly than it is high; its edge there is "
                      "within %.2g, not the tolerance.",
                      misfit);
        r.why = buf;
    } else if (misfit > tol) {
        std::snprintf(buf, sizeof buf, "The fin's edge is within %.2g, not the tolerance.", misfit);
        r.why = buf;
    }
    if (farthest > 10 * tol)
        r.why += std::string(r.why.empty() ? "" : " ") + "The curve is not on the surface: the normals are taken where the surface is nearest.";
    return r;
}

StripResult ribbonSurface(const ON_Curve& c, double distance, OffsetCorner corner, const ON_Plane& cplane, double tol)
{
    StripResult r;
    ON_Plane plane;
    if (!offsetPlane(c, cplane, tol, plane)) {
        r.why = "The curve does not lie in a plane.";
        return r;
    }
    OffsetResult off = offsetCurve(c, plane, distance, corner, tol);
    if (off.curves.size() != 1) {
        r.why = off.why.empty() ? "The curve could not be offset into one curve." : off.why;
        return r;
    }
    const ON_Curve& o = *off.curves[0];
    std::vector<std::unique_ptr<ON_Brep>> faces;
    auto face = [&](std::vector<std::unique_ptr<ON_Curve>> parts) {
        std::vector<const ON_Curve*> ptrs;
        for (const auto& p : parts) ptrs.push_back(p.get());
        JoinResult j = joinCurves(ptrs, tol);
        if (j.curves.size() != 1) return false;
        PlanarSurfaces ps = planarSurfaces({j.curves[0].get()}, plane.zaxis, tol);
        if (ps.breps.size() != 1) return false;
        faces.push_back(std::move(ps.breps[0]));
        return true;
    };
    auto pieces = explodeCurve(c, tol), offs = explodeCurve(o, tol);
    if (pieces.size() == 1 && c.IsClosed()) {
        // A closed smooth curve: one flat ring.
        PlanarSurfaces ps = planarSurfaces({&c, &o}, plane.zaxis, tol);
        if (ps.breps.size() != 1) {
            r.why = "The ribbon could not be made.";
            return r;
        }
        r.brep = std::move(ps.breps[0]);
        return r;
    }
    const double reach = std::abs(distance);
    std::vector<bool> used(pieces.size(), false);
    for (const auto& op : offs) {
        const ON_3dPoint a = op->PointAtStart(), z = op->PointAtEnd();
        // A round corner: an arc whose ends both lie `reach` from one corner of the curve.
        int corner = -1;
        for (size_t i = 0; i < pieces.size() && corner < 0; ++i) {
            const ON_3dPoint v = pieces[i]->PointAtEnd();
            if (std::abs(a.DistanceTo(v) - reach) < 10 * tol && std::abs(z.DistanceTo(v) - reach) < 10 * tol &&
                std::abs(op->PointAt(op->Domain().Mid()).DistanceTo(v) - reach) < 10 * tol)
                corner = int(i);
        }
        std::vector<std::unique_ptr<ON_Curve>> parts;
        if (corner >= 0) {
            const ON_3dPoint v = pieces[size_t(corner)]->PointAtEnd();
            parts.emplace_back(op->DuplicateCurve());
            parts.push_back(std::make_unique<ON_LineCurve>(z, v));
            parts.push_back(std::make_unique<ON_LineCurve>(v, a));
            if (!face(std::move(parts))) {
                r.why = "A corner of the ribbon could not be made.";
                return r;
            }
            continue;
        }
        // The piece of the curve it runs alongside: the nearest by their middles.
        size_t best = 0;
        double bestD = 1e300;
        const ON_3dPoint m = op->PointAt(op->Domain().Mid());
        for (size_t i = 0; i < pieces.size(); ++i) {
            const double dd = m.DistanceTo(pieces[i]->PointAt(pieces[i]->Domain().Mid()));
            if (dd < bestD) bestD = dd, best = i;
        }
        const ON_Curve& p = *pieces[best];
        used[best] = true;
        std::unique_ptr<ON_Curve> side(op->DuplicateCurve());
        if (side->PointAtStart().DistanceTo(p.PointAtEnd()) < side->PointAtEnd().DistanceTo(p.PointAtEnd())) side->Reverse();
        // p runs start to end; the offset piece is turned to run back from p's end.
        parts.emplace_back(p.DuplicateCurve());
        parts.push_back(std::make_unique<ON_LineCurve>(p.PointAtEnd(), side->PointAtEnd()));
        side->Reverse();
        parts.push_back(std::move(side));
        parts.push_back(std::make_unique<ON_LineCurve>(parts.back()->PointAtEnd(), p.PointAtStart()));
        if (!face(std::move(parts))) {
            r.why = "A piece of the ribbon could not be made.";
            return r;
        }
    }
    if (faces.empty()) {
        r.why = "The ribbon could not be made.";
        return r;
    }
    if (faces.size() == 1) {
        r.brep = std::move(faces[0]);
        return r;
    }
    std::vector<const ON_Brep*> ptrs;
    for (const auto& f : faces) ptrs.push_back(f.get());
    JoinBrepsResult j = joinBreps(ptrs, tol);
    if (j.breps.size() != 1) {
        r.why = "The pieces of the ribbon could not be joined.";
        return r;
    }
    r.brep = std::move(j.breps[0]);
    return r;
}

}  // namespace dn
