// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveFit.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveCorners.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Rebuild.h"

namespace dn {

namespace {

bool lineOrArc(const ON_Curve& c, double tol)
{
    if (ON_LineCurve::Cast(&c) || ON_ArcCurve::Cast(&c)) return true;
    if (!c.IsClosed() && c.IsLinear(tol)) return true;
    return c.IsArc(nullptr, nullptr, tol) || c.IsEllipse(nullptr, nullptr, tol);
}

int cvCount(const ON_Curve& c)
{
    ON_NurbsCurve n;
    return c.GetNurbForm(n) ? n.CVCount() : 0;
}

// How far `a` strays from `b` at most (`n` points along a, nearest points on b).
double strays(const ON_Curve& a, const ON_Curve& b, int n = 300)
{
    double worst = 0;
    for (int i = 0; i <= n; ++i) {
        const ON_3dPoint p = a.PointAt(a.Domain().ParameterAt(double(i) / n));
        worst = std::max(worst, p.DistanceTo(b.PointAt(closestParameter(b, p))));
    }
    return worst;
}

std::unique_ptr<ON_Curve> joined(std::vector<std::unique_ptr<ON_Curve>> parts, bool closed)
{
    std::unique_ptr<ON_Curve> j = parts.size() == 1 ? std::move(parts[0]) : curveFromSegments(std::move(parts), closed);
    if (!j) return nullptr;
    auto n = std::make_unique<ON_NurbsCurve>();
    if (ON_PolyCurve::Cast(j.get()) && j->GetNurbForm(*n)) return n;  // one curve, its corners as full knots
    return j;
}

// ---- fair

// Solves A x = b (n x n, dense; three right-hand sides) by elimination with pivoting. False when singular.
bool solve(std::vector<double>& A, std::vector<ON_3dVector>& b, int n)
{
    for (int c = 0; c < n; ++c) {
        int p = c;
        for (int r = c + 1; r < n; ++r)
            if (std::abs(A[size_t(r * n + c)]) > std::abs(A[size_t(p * n + c)])) p = r;
        if (std::abs(A[size_t(p * n + c)]) < 1e-300) return false;
        if (p != c) {
            for (int k = 0; k < n; ++k) std::swap(A[size_t(c * n + k)], A[size_t(p * n + k)]);
            std::swap(b[size_t(c)], b[size_t(p)]);
        }
        for (int r = c + 1; r < n; ++r) {
            const double f = A[size_t(r * n + c)] / A[size_t(c * n + c)];
            if (f == 0) continue;
            for (int k = c; k < n; ++k) A[size_t(r * n + k)] -= f * A[size_t(c * n + k)];
            b[size_t(r)] -= f * b[size_t(c)];
        }
    }
    for (int r = n - 1; r >= 0; --r) {
        ON_3dVector v = b[size_t(r)];
        for (int k = r + 1; k < n; ++k) v -= A[size_t(r * n + k)] * b[size_t(k)];
        b[size_t(r)] = v / A[size_t(r * n + r)];
    }
    return true;
}

// The control points p0 moved to make sum |third difference|^2 + w * sum |p - p0|^2 smallest, the first and last
// `fixed` of an open row staying (`cyclic`: the row goes round, none fixed).
std::vector<ON_3dPoint> faired(const std::vector<ON_3dPoint>& p0, int fixed, bool cyclic, double w)
{
    const int m = int(p0.size());
    std::vector<int> unknown(size_t(m), -1);
    int n = 0;
    for (int i = 0; i < m; ++i)
        if (cyclic || (i >= fixed && i < m - fixed)) unknown[size_t(i)] = n++;
    if (!n) return p0;
    std::vector<double> A(size_t(n) * size_t(n), 0.0);
    std::vector<ON_3dVector> b(size_t(n), ON_3dVector::ZeroVector);
    const double c3[4] = {-1, 3, -3, 1};
    const int rows = cyclic ? m : m - 3;
    for (int r = 0; r < rows; ++r) {
        int idx[4];
        for (int k = 0; k < 4; ++k) idx[k] = cyclic ? (r + k) % m : r + k;
        // d = sum c_k p_idx[k]; contributes to the normal equations of the unknowns among them.
        for (int a = 0; a < 4; ++a) {
            const int ua = unknown[size_t(idx[a])];
            if (ua < 0) continue;
            for (int k = 0; k < 4; ++k) {
                const int uk = unknown[size_t(idx[k])];
                if (uk >= 0) A[size_t(ua * n + uk)] += c3[a] * c3[k];
                else b[size_t(ua)] -= c3[a] * c3[k] * ON_3dVector(p0[size_t(idx[k])]);
            }
        }
    }
    for (int i = 0; i < m; ++i)
        if (const int u = unknown[size_t(i)]; u >= 0) {
            A[size_t(u * n + u)] += w;
            b[size_t(u)] += w * ON_3dVector(p0[size_t(i)]);
        }
    if (!solve(A, b, n)) return p0;
    std::vector<ON_3dPoint> out = p0;
    for (int i = 0; i < m; ++i)
        if (const int u = unknown[size_t(i)]; u >= 0) out[size_t(i)] = ON_3dPoint(b[size_t(u)]);
    return out;
}

// One piece faired; null when it cannot be (why).
std::unique_ptr<ON_Curve> fairPiece(const ON_Curve& piece, double tol, int keep, std::string& why)
{
    ON_NurbsCurve n;
    if (!piece.GetNurbForm(n)) return nullptr;
    if (n.IsRational()) {
        bool same = true;
        for (int i = 1; i < n.CVCount(); ++i) same = same && std::abs(n.Weight(i) - n.Weight(0)) < 1e-12;
        if (!same) {
            why = "weighted curves are left as they are";
            return nullptr;
        }
        n.MakeNonRational();
    }
    const bool periodic = n.IsPeriodic();
    const int m = periodic ? n.CVCount() - n.Degree() : n.CVCount();
    if (m < 6) {
        why = "too few control points to fair";
        return nullptr;
    }
    std::vector<ON_3dPoint> p0(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i) n.GetCV(i, p0[size_t(i)]);
    const int fixed = keep + 1;
    auto make = [&](double w) {
        const auto p = faired(p0, fixed, periodic, w);
        auto c = std::make_unique<ON_NurbsCurve>(n);
        for (int i = 0; i < c->CVCount(); ++i) c->SetCV(i, p[size_t(periodic ? i % m : i)]);
        return c;
    };
    // The most smoothing (the smallest weight on staying put) that moves it at most tol.
    double lo = -8, hi = 8;  // log10 of the weight, relative to the size of the third differences
    std::unique_ptr<ON_NurbsCurve> best;
    for (int it = 0; it < 20; ++it) {
        const double mid = 0.5 * (lo + hi);
        auto c = make(std::pow(10.0, mid));
        if (strays(*c, piece, 120) <= tol && strays(piece, *c, 120) <= tol) {
            best = std::move(c);
            hi = mid;
        } else {
            lo = mid;
        }
    }
    if (!best) best = make(std::pow(10.0, hi));
    // Checked finer than while searching: if it strays a little past the tolerance between those points, a little less.
    for (int i = 0; i < 8 && (strays(*best, piece) > tol || strays(piece, *best) > tol); ++i) {
        hi += 0.25;
        best = make(std::pow(10.0, hi));
    }
    return best;
}

}  // namespace

int curvatureFlips(const ON_Curve& c)
{
    const int n = 2000;
    std::vector<ON_3dVector> K(static_cast<size_t>(n + 1));
    double kmax = 0;
    for (int i = 0; i <= n; ++i) {
        ON_3dPoint p;
        ON_3dVector d1, d2, T;
        c.Ev2Der(c.Domain().ParameterAt(double(i) / n), p, d1, d2);
        ON_EvCurvature(d1, d2, T, K[size_t(i)]);
        kmax = std::max(kmax, K[size_t(i)].Length());
    }
    int flips = 0;
    ON_3dVector last = ON_3dVector::ZeroVector;
    for (const auto& k : K) {
        if (k.Length() < 0.02 * kmax) continue;  // nearly straight here: no side
        if (last.Length() > 0 && last * k < 0) ++flips;
        last = k;
    }
    return flips;
}

FitResult refitToTolerance(const ON_Curve& c, double tol, int degree, double docTol)
{
    FitResult r;
    r.before = cvCount(c);
    const auto pieces = piecesAtCorners(c, docTol, ON_PI / 180, false);
    bool any = false;
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (const auto& p : pieces) {
        if (lineOrArc(*p, docTol)) {
            parts.emplace_back(p->DuplicateCurve());
            continue;
        }
        any = true;
        const bool closed = p->IsClosed();
        const int least = closed ? degree + 2 : degree + 1;
        auto fit = [&](int pts, double& dev) {
            std::string why;
            return rebuildCurve(*p, pts, degree, false, dev, why);
        };
        // Doubling until it fits, then halving the gap to the fewest that do.
        int good = 0, bad = least - 1;
        std::unique_ptr<ON_NurbsCurve> best;
        double bestDev = 0;
        for (int pts = least; pts <= 4096; pts = std::max(pts + 1, pts * 2)) {
            double dev = 0;
            auto f = fit(pts, dev);
            if (f && dev <= tol) {
                good = pts, best = std::move(f), bestDev = dev;
                break;
            }
            bad = pts;
        }
        if (!best) {
            r.why = "A piece could not be fitted within the tolerance.";
            return r;
        }
        while (good - bad > 1) {
            const int mid = (good + bad) / 2;
            double dev = 0;
            auto f = fit(mid, dev);
            if (f && dev <= tol) good = mid, best = std::move(f), bestDev = dev;
            else bad = mid;
        }
        r.deviation = std::max(r.deviation, bestDev);
        parts.push_back(std::move(best));
    }
    if (!any) {
        r.why = "lines and arcs need no refitting";
        return r;
    }
    r.curve = joined(std::move(parts), c.IsClosed());
    if (!r.curve) {
        r.why = "The refitted pieces could not be put together.";
        return r;
    }
    r.after = cvCount(*r.curve);
    return r;
}

FairResult fairCurve(const ON_Curve& c, double tol, int keep, double docTol)
{
    FairResult r;
    r.flipsBefore = curvatureFlips(c);
    const auto pieces = piecesAtCorners(c, docTol, ON_PI / 180, false);
    bool any = false;
    std::string why;
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (const auto& p : pieces) {
        if (lineOrArc(*p, docTol)) {
            parts.emplace_back(p->DuplicateCurve());
            continue;
        }
        auto f = fairPiece(*p, tol, keep, why);
        if (!f) {
            parts.emplace_back(p->DuplicateCurve());
            continue;
        }
        any = true;
        r.moved = std::max(r.moved, std::max(strays(*f, *p), strays(*p, *f)));
        parts.push_back(std::move(f));
    }
    if (!any) {
        r.why = why.empty() ? "lines and arcs need no fairing" : why;
        return r;
    }
    r.curve = joined(std::move(parts), c.IsClosed());
    if (!r.curve) {
        r.why = "The faired pieces could not be put together.";
        return r;
    }
    r.flipsAfter = curvatureFlips(*r.curve);
    return r;
}

}  // namespace dn
