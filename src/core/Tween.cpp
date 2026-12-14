// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Tween.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "core/CurveMath.h"
#include "core/CurveCorners.h"
#include "core/CurveTools.h"
#include "core/Loft.h"
#include "core/Rebuild.h"

namespace dn {

namespace {

// a and b compatible (one direction, seams lined up, one degree and knot vector): the curve whose control points are
// a share s of the way from a's to b's (in homogeneous form, so weighted curves blend as such).
std::unique_ptr<ON_NurbsCurve> between(const ON_NurbsCurve& a, const ON_NurbsCurve& b, double s)
{
    auto c = std::make_unique<ON_NurbsCurve>(a);
    const int dim = a.CVSize();
    std::vector<double> pa(static_cast<size_t>(dim)), pb(static_cast<size_t>(dim)), pc(static_cast<size_t>(dim));
    for (int i = 0; i < a.CVCount(); ++i) {
        a.GetCV(i, a.IsRational() ? ON::homogeneous_rational : ON::not_rational, pa.data());
        b.GetCV(i, b.IsRational() ? ON::homogeneous_rational : ON::not_rational, pb.data());
        for (int d = 0; d < dim; ++d) pc[size_t(d)] = (1 - s) * pa[size_t(d)] + s * pb[size_t(d)];
        c->SetCV(i, a.IsRational() ? ON::homogeneous_rational : ON::not_rational, pc.data());
    }
    return c;
}

// A curve measured along a fine polyline: points at fractions of its length, and the fraction a parameter is at.
struct Lengths {
    const ON_Curve& c;
    std::vector<double> ts, len;
    explicit Lengths(const ON_Curve& curve) : c(curve)
    {
        const int n = 4000;
        const ON_Interval d = c.Domain();
        ts.resize(n + 1);
        len.assign(n + 1, 0.0);
        ON_3dPoint prev = c.PointAt(d.Min());
        for (int i = 0; i <= n; ++i) {
            ts[size_t(i)] = d.ParameterAt(double(i) / n);
            const ON_3dPoint p = c.PointAt(ts[size_t(i)]);
            if (i) len[size_t(i)] = len[size_t(i - 1)] + p.DistanceTo(prev);
            prev = p;
        }
    }
    ON_3dPoint at(double f) const
    {
        f = std::clamp(f, 0.0, 1.0);
        const double want = f * len.back();
        size_t i = size_t(std::max<ptrdiff_t>(1, std::lower_bound(len.begin(), len.end(), want) - len.begin()));
        i = std::min(i, len.size() - 1);
        const double seg = len[i] - len[i - 1];
        const double s = seg > 0 ? (want - len[i - 1]) / seg : 0;
        return c.PointAt((1 - s) * ts[i - 1] + s * ts[i]);
    }
    double fractionOf(double t) const
    {
        size_t i = size_t(std::max<ptrdiff_t>(1, std::lower_bound(ts.begin(), ts.end(), t) - ts.begin()));
        i = std::min(i, ts.size() - 1);
        const double s = ts[i] > ts[i - 1] ? (t - ts[i - 1]) / (ts[i] - ts[i - 1]) : 0;
        return ((1 - s) * len[i - 1] + s * len[i]) / std::max(len.back(), 1e-300);
    }
};

// Where `c` turns sharply (a corner) or its bending jumps (a line running into an arc), as fractions of its length
// in (0, 1); for a closed curve also 0 when its seam is such a place. The curves between are cut there and each piece
// made on its own: one curve forced through points across such a place ripples.
std::vector<double> corners(const ON_Curve& c, const Lengths& L)
{
    std::vector<double> out;
    const ON_Interval d = c.Domain();
    const double cosTol = std::cos(ON_PI / 180);
    double t = d.Min(), t1 = 0;
    while (c.GetNextDiscontinuity(ON::continuity::G2_locus_continuous, t, d.Max(), &t1, nullptr, nullptr, cosTol)) {
        if (!(t1 > t) || t1 >= d.Max()) break;
        out.push_back(L.fractionOf(t1));
        t = t1;
    }
    if (c.IsClosed()) {
        ON_3dPoint p;
        ON_3dVector a1, a2, b1, b2, ta, ka, tb, kb;
        c.Ev2Der(d.Min(), p, a1, a2, 1);
        c.Ev2Der(d.Max(), p, b1, b2, -1);
        ON_EvCurvature(a1, a2, ta, ka);
        ON_EvCurvature(b1, b2, tb, kb);
        const double kmax = std::max(ka.Length(), kb.Length());
        if (ta * tb < cosTol || (ka - kb).Length() > 0.05 * kmax + 1e-12) out.push_back(0.0);
    }
    return out;
}

// A cubic curve through the points (parameters by chord length, a knot at each), leaving the first point along `t0`
// and arriving at the last along `t1` (unit directions): the classic clamped spline, so a piece meeting a corner keeps
// bending right up to it instead of running straight there.
std::unique_ptr<ON_NurbsCurve> throughWithEnds(const std::vector<ON_3dPoint>& q, const ON_3dVector& t0, const ON_3dVector& t1)
{
    const int n = int(q.size()) - 1;  // points 0..n
    if (n < 1) return nullptr;
    std::vector<double> u(size_t(n + 1), 0.0);
    for (int k = 1; k <= n; ++k) u[size_t(k)] = u[size_t(k - 1)] + q[size_t(k)].DistanceTo(q[size_t(k - 1)]);
    const double total = u.back();
    if (total <= 0) return nullptr;
    for (double& x : u) x /= total;
    const int cvs = n + 3;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, cvs);
    // Knots: 0 0 0, u1 .. u(n-1), 1 1 1.
    for (int i = 0; i < 3; ++i) c->SetKnot(i, 0.0), c->SetKnot(cvs + 1 - i, 1.0);
    for (int k = 1; k < n; ++k) c->SetKnot(2 + k, u[size_t(k)]);
    // The ends and their directions fix two control points at each end (|C'| is about the chord length).
    std::vector<ON_3dPoint> P(static_cast<size_t>(cvs));
    P[0] = q[0];
    P[1] = q[0] + (u.size() > 2 ? u[1] : 1.0) / 3 * total * t0;
    P[size_t(cvs - 1)] = q.back();
    P[size_t(cvs - 2)] = q.back() - (u.size() > 2 ? 1 - u[size_t(n - 1)] : 1.0) / 3 * total * t1;
    // The points in between: C(u_k) = q_k, each touching three control points; unknowns P2 .. P(cvs-3).
    const int m = cvs - 4;
    if (m > 0) {
        std::vector<std::array<double, 3>> row(static_cast<size_t>(m));  // coefficients of unknowns j-1, j, j+1
        std::vector<ON_3dPoint> rhs(static_cast<size_t>(m));
        for (int k = 1; k < n; ++k) {
            const int span = ON_NurbsSpanIndex(4, cvs, c->Knot(), u[size_t(k)], 1, 0);
            double N[16] = {};  // ON_EvaluateNurbsBasis works in order * order entries
            ON_EvaluateNurbsBasis(4, c->Knot() + span, u[size_t(k)], N);
            const int j = k - 1;  // this row's own unknown (control point k + 1)
            ON_3dPoint b = q[size_t(k)];
            row[size_t(j)] = {0, 0, 0};
            for (int a = 0; a < 4; ++a) {
                const int cv = span + a, x = cv - 2;
                if (N[a] == 0) continue;
                if (x < 0 || x >= m) b -= N[a] * P[size_t(cv)];
                else if (x >= j - 1 && x <= j + 1) row[size_t(j)][size_t(x - j + 1)] += N[a];
                else return nullptr;
            }
            rhs[size_t(j)] = b;
        }
        // Tridiagonal solve.
        for (int j = 1; j < m; ++j) {
            if (std::abs(row[size_t(j - 1)][1]) < 1e-300) return nullptr;
            const double w = row[size_t(j)][0] / row[size_t(j - 1)][1];
            row[size_t(j)][1] -= w * row[size_t(j - 1)][2];
            rhs[size_t(j)] -= w * rhs[size_t(j - 1)];
        }
        std::vector<ON_3dPoint> x(static_cast<size_t>(m));
        for (int j = m - 1; j >= 0; --j) {
            ON_3dPoint v = rhs[size_t(j)];
            if (j + 1 < m) v -= row[size_t(j)][2] * x[size_t(j + 1)];
            if (std::abs(row[size_t(j)][1]) < 1e-300) return nullptr;
            x[size_t(j)] = v / row[size_t(j)][1];
        }
        for (int j = 0; j < m; ++j) P[size_t(j + 2)] = x[size_t(j)];
    }
    for (int i = 0; i < cvs; ++i) c->SetCV(i, P[size_t(i)]);
    return c->IsValid() ? std::move(c) : nullptr;
}

}  // namespace

namespace {

// One curve a share s of the way from A to B (lined up, as matchSections leaves them): see SamplePoints in
// tweenCurves. Null when it cannot be made.
std::unique_ptr<ON_NurbsCurve> sampledBetween(const ON_NurbsCurve& A, const ON_NurbsCurve& B, double s, bool closed, int samples,
                                              double tol)
{
    const Lengths la(A), lb(B);
    std::vector<double> cuts = corners(A, la);
    for (double f : corners(B, lb)) cuts.push_back(f);
    std::sort(cuts.begin(), cuts.end());
    std::vector<double> breaks;
    for (double f : cuts)
        if (breaks.empty() || f - breaks.back() > 1e-6) breaks.push_back(f);
    if (closed && breaks.size() > 1 && breaks.front() + 1 - breaks.back() < 1e-6) breaks.pop_back();
    // The pieces as [from, to] fractions (closed: round past 1).
    std::vector<std::pair<double, double>> pieces;
    if (!closed) {
        double from = 0;
        for (double f : breaks)
            if (f > 1e-6 && f < 1 - 1e-6) pieces.emplace_back(from, f), from = f;
        pieces.emplace_back(from, 1.0);
    } else if (!breaks.empty()) {
        for (size_t i = 0; i < breaks.size(); ++i)
            pieces.emplace_back(breaks[i], i + 1 < breaks.size() ? breaks[i + 1] : breaks[0] + 1);
    }
    auto blend = [&](double f) {
        // Closed: round past 1. Open: only clamp (修正 2026-11-19, batch 29A: wrapping first turned the end, f = 1, into
        // the start, so a line and an arc gave closed in-between curves).
        if (closed) f -= std::floor(f);
        else f = std::clamp(f, 0.0, 1.0);
        return ON_3dPoint((1 - s) * la.at(f) + s * lb.at(f));
    };
    ON_BoundingBox box;
    for (int i = 0; i <= 64; ++i) box.Set(blend(i / 64.0), true);
    const double limit = std::max(0.005 * box.Diagonal().Length(), tol);
    std::unique_ptr<ON_NurbsCurve> made;
    for (int n = std::max(4, samples); n <= 4096 && !made; n *= 2) {
        std::vector<std::unique_ptr<ON_Curve>> parts;
        bool ok = true, close = true;
        if (pieces.empty()) {  // closed and smooth all round: one periodic curve
            std::vector<ON_3dPoint> pts;
            for (int i = 0; i < n; ++i) pts.push_back(blend(double(i) / n));
            auto c = curveThroughPoints(pts, 3, true);
            if (!c) ok = false;
            else {
                for (int i = 0; i < n && close; ++i) {
                    const ON_3dPoint q = blend((i + 0.5) / n);
                    close = q.DistanceTo(c->PointAt(closestParameter(*c, q))) <= limit;
                }
                parts.push_back(std::move(c));
            }
        } else {
            for (const auto& [f0, f1] : pieces) {
                const int pn = std::max(4, int(std::ceil(n * (f1 - f0))) + 1);
                std::vector<ON_3dPoint> pts;
                for (int i = 0; i < pn; ++i) pts.push_back(blend(f0 + (f1 - f0) * i / (pn - 1)));
                // The blend's own directions at the piece's ends, from just inside it.
                const double e = std::max((f1 - f0) * 1e-3, 1e-6);
                ON_3dVector d0 = blend(f0 + e) - blend(f0), d1 = blend(f1) - blend(f1 - e);
                if (!d0.Unitize()) d0 = pts[1] - pts[0], d0.Unitize();
                if (!d1.Unitize()) d1 = pts[size_t(pn - 1)] - pts[size_t(pn - 2)], d1.Unitize();
                auto c = throughWithEnds(pts, d0, d1);
                if (!c) {
                    ok = false;
                    break;
                }
                for (int i = 0; i + 1 < pn && close; ++i) {
                    const ON_3dPoint q = blend(f0 + (f1 - f0) * (i + 0.5) / (pn - 1));
                    close = q.DistanceTo(c->PointAt(closestParameter(*c, q))) <= limit;
                }
                parts.push_back(std::move(c));
            }
        }
        if (!ok) break;
        if (!close && n * 2 <= 4096) continue;
        // One NURBS curve, its corners kept as full knots.
        std::unique_ptr<ON_Curve> joined = parts.size() == 1 ? std::move(parts[0]) : curveFromSegments(std::move(parts), closed);
        auto nc = std::make_unique<ON_NurbsCurve>();
        if (joined && joined->GetNurbForm(*nc)) made = std::move(nc);
        else break;
    }
    return made;
}

// The largest radius every corner of `c` can be rounded with at once (0: no corners, or none fits).
double largestRound(const ON_Curve& c, double tol)
{
    ON_BoundingBox box;
    c.GetBoundingBox(box);
    const CornersResult x = filletCorners(c, box.Diagonal().Length(), tol, ON_PI / 180);
    if (!x.corners) return 0;
    if (!x.skipped) return box.Diagonal().Length();
    return 0.98 * x.largest;
}

// `c` with its corners rounded with radius r (as it is when r is nothing, or the rounding fails).
std::unique_ptr<ON_Curve> rounded(const ON_Curve& c, double r, double tol)
{
    if (r > tol) {
        CornersResult x = filletCorners(c, r, tol, ON_PI / 180);
        if (x.curve) return std::move(x.curve);
    }
    return std::unique_ptr<ON_Curve>(c.DuplicateCurve());
}

}  // namespace

bool sameStructure(const ON_Curve& a, const ON_Curve& b)
{
    ON_NurbsCurve na, nb;
    if (!a.GetNurbForm(na) || !b.GetNurbForm(nb)) return false;
    if (na.Degree() != nb.Degree() || na.CVCount() != nb.CVCount() || na.IsRational() != nb.IsRational() ||
        na.IsPeriodic() != nb.IsPeriodic())
        return false;
    const ON_Interval da = na.Domain(), db = nb.Domain();
    for (int i = 0; i < na.KnotCount(); ++i)
        if (std::abs(da.NormalizedParameterAt(na.Knot(i)) - db.NormalizedParameterAt(nb.Knot(i))) > 1e-9) return false;
    if (na.IsRational())
        for (int i = 0; i < na.CVCount(); ++i)
            if (std::abs(na.Weight(i) / na.Weight(0) - nb.Weight(i) / nb.Weight(0)) > 1e-9) return false;
    return true;
}

TweenResult tweenCurves(const ON_Curve& a, const ON_Curve& b, int count, TweenMatch match, int samples, double tol)
{
    TweenResult r;
    if (a.IsClosed() != b.IsClosed()) {
        r.why = "The curves must be both closed or both open.";
        return r;
    }
    count = std::max(1, count);
    std::unique_ptr<ON_NurbsCurve> fa, fb;  // refitted (Refit)
    const ON_Curve *ca = &a, *cb = &b;
    if (match == TweenMatch::Refit) {
        ON_NurbsCurve na, nb;
        if (!a.GetNurbForm(na) || !b.GetNurbForm(nb)) {
            r.why = "A curve could not be used.";
            return r;
        }
        const int pts = std::max({na.CVCount(), nb.CVCount(), 4});
        double dev = 0;
        std::string why;
        fa = rebuildCurve(a, pts, 3, false, dev, why);
        if (fa) fb = rebuildCurve(b, pts, 3, false, dev, why);
        if (!fa || !fb) {
            r.why = why.empty() ? "The curves could not be refitted." : why;
            return r;
        }
        ca = fa.get(), cb = fb.get();
    }
    if (match == TweenMatch::Auto) {
        match = sameStructure(a, b) ? TweenMatch::None : TweenMatch::SamplePoints;
        r.sampled = match == TweenMatch::SamplePoints;
    }
    std::vector<ON_NurbsCurve> m;
    if (!matchSections({ca, cb}, m, r.why)) return r;
    const bool closed = a.IsClosed();
    if (match != TweenMatch::SamplePoints) {
        for (int k = 1; k <= count; ++k) r.curves.push_back(between(m[0], m[1], double(k) / (count + 1)));
        return r;
    }
    // SamplePoints: the two curves (lined up as matched) paired by length, cut where either has a corner (the curves
    // between have their corners there too), and each piece made a smooth curve through its blended points. A piece
    // has no corner inside, so passing through its points does not ripple. Points are added until the curves lie
    // within 0.5 % of their size of the blend.
    // Auto, the curves built differently: corners fade along the row instead of keeping their sharpness to the end. The
    // k-th curve is taken between the two with their corners rounded first, a's with a radius growing as the curve
    // moves away from a (s squared of the largest that fits: the first ones nearly sharp), b's the other way round.
    const bool fade = r.sampled;
    const double ra = fade ? largestRound(a, tol) : 0, rb = fade ? largestRound(b, tol) : 0;
    for (int k = 1; k <= count; ++k) {
        const double s = double(k) / (count + 1);
        std::unique_ptr<ON_NurbsCurve> made;
        if (ra > 0 || rb > 0) {
            const auto A = rounded(a, s * s * ra, tol), B = rounded(b, (1 - s) * (1 - s) * rb, tol);
            std::vector<ON_NurbsCurve> mk;
            if (matchSections({A.get(), B.get()}, mk, r.why)) made = sampledBetween(mk[0], mk[1], s, closed, samples, tol);
        } else {
            made = sampledBetween(m[0], m[1], s, closed, samples, tol);
        }
        if (!made) {
            r.curves.clear();
            r.why = "A curve could not be made from the sampled points.";
            return r;
        }
        r.curves.push_back(std::move(made));
    }
    (void)tol;
    return r;
}

}  // namespace dn
