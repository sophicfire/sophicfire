// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Helix.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace dn {

ON_3dPoint helixPoint(const HelixSpec& s, double t)
{
    const double a = (s.left ? -1 : 1) * 2 * ON_PI * s.turns * t;
    const double r = s.r0 + (s.r1 - s.r0) * t;
    return s.frame.origin + r * (std::cos(a) * s.frame.xaxis + std::sin(a) * s.frame.yaxis) + t * s.length * s.frame.zaxis;
}

namespace {

// The cubic B-spline basis functions on knots `k` (full knot vector, ON style with the end knots once) that are not
// zero at `t`: their values, and the index of the first.
int basisAt(const std::vector<double>& k, double t, double out[4])
{
    // openNURBS knots: n + 2 entries for n control points of a cubic; the full vector repeats each end once more.
    std::vector<double> u;
    u.reserve(k.size() + 2);
    u.push_back(k.front());
    u.insert(u.end(), k.begin(), k.end());
    u.push_back(k.back());
    const int n = int(u.size()) - 4;  // control points
    int span = 3;
    while (span < n - 1 && t >= u[size_t(span + 1)]) ++span;
    double left[4], right[4];
    out[0] = 1;
    for (int j = 1; j <= 3; ++j) {
        left[j] = t - u[size_t(span + 1 - j)];
        right[j] = u[size_t(span + j)] - t;
        double saved = 0;
        for (int r = 0; r < j; ++r) {
            const double tmp = out[r] / (right[r + 1] + left[j - r]);
            out[r] = saved + right[r + 1] * tmp;
            saved = left[j - r] * tmp;
        }
        out[j] = saved;
    }
    return span - 3;
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> helixCurve(const HelixSpec& s, double tol)
{
    if (!(s.turns > 0) || !(std::max(std::abs(s.r0), std::abs(s.r1)) > 0) || s.r0 < 0 || s.r1 < 0) return nullptr;
    if (!(std::abs(s.length) > 0) && std::abs(s.r1 - s.r0) <= 0) return nullptr;
    // Measured between the samples the fit used (where it strays most), at the same parameter (an upper bound).
    for (int k = 8;; k *= 2) {
        auto c = helixFit(s, k);
        if (!c) return nullptr;
        const int spans = c->CVCount() - 3;
        double worst = 0;
        for (int i = 0; i < spans * 24; ++i) {
            const double t = (i + 0.5) / (spans * 24);
            worst = std::max(worst, c->PointAt(t).DistanceTo(helixPoint(s, t)));
        }
        if (worst <= tol / 2 || k >= 512) return c;
    }
}

std::unique_ptr<ON_NurbsCurve> helixFit(const HelixSpec& s, int spansPerTurn)
{
    const int spans = std::max(4, int(std::ceil(spansPerTurn * s.turns - 1e-9)));
    const int n = spans + 3;  // control points
    std::vector<double> knots;  // openNURBS form: n + 2
    for (int i = 0; i < 2; ++i) knots.push_back(0);
    for (int i = 0; i <= spans; ++i) knots.push_back(double(i) / spans);
    for (int i = 0; i < 2; ++i) knots.push_back(1);
    // Least squares on many samples, the end points held exactly; the system is banded (width 7), solved by
    // Cholesky in band form.
    const int samples = spans * 12 + 1;
    const int m = n - 2;  // unknowns: the inner control points
    const int bw = 3;     // half bandwidth
    std::vector<double> band(size_t(m) * (bw + 1), 0.0);  // band[i][d]: row i, column i + d
    std::vector<ON_3dVector> rhs(size_t(m), ON_3dVector::ZeroVector);
    const ON_3dPoint p0 = helixPoint(s, 0), p1 = helixPoint(s, 1);
    for (int q = 0; q < samples; ++q) {
        const double t = double(q) / (samples - 1);
        double b[4];
        const int first = basisAt(knots, t, b);
        ON_3dVector target = helixPoint(s, t) - ON_3dPoint::Origin;
        for (int a = 0; a < 4; ++a) {
            const int i = first + a;
            if (i == 0) target -= b[a] * ON_3dVector(p0);
            if (i == n - 1) target -= b[a] * ON_3dVector(p1);
        }
        for (int a = 0; a < 4; ++a) {
            const int i = first + a - 1;  // unknown index
            if (i < 0 || i >= m) continue;
            rhs[size_t(i)] += b[a] * target;
            for (int c = a; c < 4; ++c) {
                const int j = first + c - 1;
                if (j < 0 || j >= m) continue;
                band[size_t(i) * (bw + 1) + size_t(j - i)] += b[a] * b[c];
            }
        }
    }
    // Cholesky: A = L L^T, L stored in the same band (L[i][i-d] at band[i-d][d]).
    auto at = [&](int i, int j) -> double& { return band[size_t(std::min(i, j)) * (bw + 1) + size_t(std::abs(i - j))]; };
    for (int i = 0; i < m; ++i) {
        for (int j = std::max(0, i - bw); j <= i; ++j) {
            double sum = at(i, j);
            for (int k = std::max(0, i - bw); k < j; ++k) sum -= at(i, k) * at(j, k);
            if (i == j) {
                if (!(sum > 0)) return nullptr;
                at(i, i) = std::sqrt(sum);
            } else {
                at(i, j) = sum / at(j, j);
            }
        }
    }
    std::vector<ON_3dVector> y(static_cast<size_t>(m), ON_3dVector::ZeroVector);
    for (int i = 0; i < m; ++i) {
        ON_3dVector v = rhs[size_t(i)];
        for (int k = std::max(0, i - bw); k < i; ++k) v -= at(i, k) * y[size_t(k)];
        y[size_t(i)] = v / at(i, i);
    }
    std::vector<ON_3dVector> x(static_cast<size_t>(m), ON_3dVector::ZeroVector);
    for (int i = m - 1; i >= 0; --i) {
        ON_3dVector v = y[size_t(i)];
        for (int k = i + 1; k <= std::min(m - 1, i + bw); ++k) v -= at(k, i) * x[size_t(k)];
        x[size_t(i)] = v / at(i, i);
    }
    auto c = std::make_unique<ON_NurbsCurve>(3, false, 4, n);
    for (int i = 0; i < n + 2; ++i) c->SetKnot(i, knots[size_t(i)]);
    c->SetCV(0, p0);
    for (int i = 0; i < m; ++i) c->SetCV(i + 1, ON_3dPoint(x[size_t(i)]));
    c->SetCV(n - 1, p1);
    return c;
}

}  // namespace dn
