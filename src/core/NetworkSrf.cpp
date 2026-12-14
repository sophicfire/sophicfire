// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "NetworkSrf.h"

#include <algorithm>
#include <cmath>
#include <deque>

#include "core/CurveMath.h"
#include "core/Rebuild.h"

namespace dn {

namespace {

// Weights w such that the natural cubic spline through (t[k], y[k]) at x is sum w[k] y[k] (a linear
// operator: the Gordon surface needs one). Two points: straight.
std::vector<double> splineWeights(const std::vector<double>& t, double x)
{
    const size_t n = t.size();
    std::vector<double> w(n, 0.0);
    if (n == 2) {
        const double f = (x - t[0]) / (t[1] - t[0]);
        w[0] = 1 - f, w[1] = f;
        return w;
    }
    size_t seg = 0;
    while (seg + 2 < n && x > t[seg + 1]) ++seg;
    const double h = t[seg + 1] - t[seg];
    const double A = (t[seg + 1] - x) / h, B = (x - t[seg]) / h;
    // Second derivatives M for unit data e_k (natural ends: M0 = Mn-1 = 0), by the tridiagonal system.
    for (size_t k = 0; k < n; ++k) {
        std::vector<double> y(n, 0.0);
        y[k] = 1;
        const size_t m = n - 2;
        std::vector<double> a(m), b(m), c(m), d(m);
        for (size_t i = 1; i + 1 < n; ++i) {
            const double h0 = t[i] - t[i - 1], h1 = t[i + 1] - t[i];
            a[i - 1] = h0, b[i - 1] = 2 * (h0 + h1), c[i - 1] = h1;
            d[i - 1] = 6 * ((y[i + 1] - y[i]) / h1 - (y[i] - y[i - 1]) / h0);
        }
        for (size_t i = 1; i < m; ++i) {
            const double f = a[i] / b[i - 1];
            b[i] -= f * c[i - 1];
            d[i] -= f * d[i - 1];
        }
        std::vector<double> M(n, 0.0);
        for (size_t i = m; i-- > 0;) M[i + 1] = (d[i] - (i + 1 < m ? c[i] * M[i + 2] : 0)) / b[i];
        w[k] = A * y[seg] + B * y[seg + 1] + ((A * A * A - A) * M[seg] + (B * B * B - B) * M[seg + 1]) * h * h / 6;
    }
    return w;
}

// A curve of the network, made to run from its first crossing to its last with the crossings at the
// shared parameters `at` (by arc length between neighbouring crossings).
struct Strand {
    std::unique_ptr<ON_Curve> c;
    std::vector<double> t;     // its parameters at the crossings, in order
    std::vector<double> len;   // length from the curve's start to each crossing
    // The curve's own parameter as a smooth function of the shared parameter u: a spline through the
    // crossings (with crossings only at its ends, a plain rescaling, so the curve keeps its own form and
    // knots); straight between crossings if the spline would run backwards somewhere.
    mutable int smooth = -1;
    double paramAt(double u, const std::vector<double>& at) const
    {
        if (smooth < 0) {
            smooth = 1;
            double last = -1e300;
            for (int k = 0; k <= 400 && smooth; ++k) {
                const auto w = splineWeights(at, double(k) / 400);
                double p = 0;
                for (size_t i = 0; i < w.size(); ++i) p += w[i] * t[i];
                if (p < last) smooth = 0;
                last = p;
            }
        }
        if (smooth == 1) {
            const auto w = splineWeights(at, u);
            double p = 0;
            for (size_t i = 0; i < w.size(); ++i) p += w[i] * t[i];
            return std::clamp(p, t.front(), t.back());
        }
        size_t j = 0;
        while (j + 2 < at.size() && u > at[j + 1]) ++j;
        const double f = std::clamp((u - at[j]) / (at[j + 1] - at[j]), 0.0, 1.0);
        return t[j] + f * (t[j + 1] - t[j]);
    }
    // The shared parameter where the curve is at its own parameter p (the mapping inverted).
    double uOf(double p, const std::vector<double>& at) const
    {
        double lo = 0, hi = 1;
        for (int it = 0; it < 60; ++it) {
            const double mid = 0.5 * (lo + hi);
            (paramAt(mid, at) < p ? lo : hi) = mid;
        }
        return 0.5 * (lo + hi);
    }
    std::vector<ON_3dPoint> pointsAt(const std::vector<double>& us, const std::vector<double>& at) const
    {
        std::vector<ON_3dPoint> out;
        for (double u : us) out.push_back(c->PointAt(paramAt(u, at)));
        return out;
    }
};

}  // namespace

NetworkResult networkSurface(const std::vector<const ON_Curve*>& curves, double tol)
{
    NetworkResult out;
    const size_t n = curves.size();
    const double gapTol = 10 * tol;
    std::vector<std::vector<std::vector<CurveHit>>> hit(n, std::vector<std::vector<CurveHit>>(n));
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j) {
            hit[i][j] = intersectCurves(*curves[i], *curves[j], gapTol);
            for (const auto& h : hit[i][j]) hit[j][i].push_back({h.tb, h.ta, h.point});
        }
    // Two directions: colour the crossing graph with two colours.
    std::vector<int> colour(n, -1);
    colour[0] = 0;
    std::deque<size_t> queue{0};
    while (!queue.empty()) {
        const size_t i = queue.front();
        queue.pop_front();
        for (size_t j = 0; j < n; ++j) {
            if (j == i || hit[i][j].empty()) continue;
            if (colour[j] < 0) {
                colour[j] = 1 - colour[i];
                queue.push_back(j);
            } else if (colour[j] == colour[i]) {
                out.bad = {i, j};
                out.why = "Two curves of the same direction cross each other; the network cannot be sorted into two directions.";
                return out;
            }
        }
    }
    for (size_t i = 0; i < n; ++i)
        if (colour[i] < 0) {
            out.bad = {i};
            out.why = "A curve does not cross any other curve of the network.";
            return out;
        }
    std::vector<size_t> A, B;
    for (size_t i = 0; i < n; ++i) (colour[i] == 0 ? A : B).push_back(i);
    if (A.size() < 2 || B.size() < 2) {
        out.why = "The network needs at least two curves in each direction.";
        return out;
    }
    for (size_t a : A)
        for (size_t b : B)
            if (hit[a][b].size() != 1) {
                out.bad = {a, b};
                out.why = hit[a][b].empty() ? "Two curves of different directions do not cross."
                                            : "Two curves cross more than once; that network is not handled yet.";
                return out;
            }
    // Order each direction by where its curves cross the first curve of the other direction.
    std::sort(B.begin(), B.end(), [&](size_t x, size_t y) { return hit[A[0]][x][0].ta < hit[A[0]][y][0].ta; });
    std::sort(A.begin(), A.end(), [&](size_t x, size_t y) { return hit[B[0]][x][0].ta < hit[B[0]][y][0].ta; });
    // Strands: each curve turned to run the same way as its direction's order.
    auto strands = [&](const std::vector<size_t>& mine, const std::vector<size_t>& other, std::vector<Strand>& s) -> bool {
        for (size_t k : mine) {
            Strand st;
            st.c.reset(curves[k]->DuplicateCurve());
            for (size_t o : other) st.t.push_back(hit[k][o][0].ta);
            if (st.t.back() < st.t.front()) {
                st.c->Reverse();  // parameter t becomes -t
                for (double& t : st.t) t = -t;
            }
            for (size_t i = 1; i < st.t.size(); ++i)
                if (!(st.t[i] > st.t[i - 1])) {
                    out.bad = {k};
                    out.why = "A curve crosses the other direction's curves out of order.";
                    return false;
                }
            const double t0 = st.c->Domain().Min();
            for (double t : st.t) st.len.push_back(arcLength(*st.c, t0, t));
            s.push_back(std::move(st));
        }
        return true;
    };
    std::vector<Strand> SA, SB;
    if (!strands(A, B, SA) || !strands(B, A, SB)) return out;
    // Shared parameters: the crossings' average place along their curves (0..1 between the outer ones).
    auto shared = [](const std::vector<Strand>& s) {
        const size_t m = s[0].len.size();
        std::vector<double> at(m, 0.0);
        for (const Strand& st : s)
            for (size_t j = 0; j < m; ++j) at[j] += (st.len[j] - st.len[0]) / (st.len[m - 1] - st.len[0]) / double(s.size());
        at.front() = 0, at.back() = 1;
        return at;
    };
    const std::vector<double> U = shared(SA), V = shared(SB);  // U: along the A curves (one per B curve)
    // Crossings: the middle of the two curves' points (they may miss each other a little).
    std::vector<std::vector<ON_3dPoint>> X(A.size(), std::vector<ON_3dPoint>(B.size()));
    for (size_t i = 0; i < A.size(); ++i)
        for (size_t j = 0; j < B.size(); ++j) {
            const ON_3dPoint pa = SA[i].c->PointAt(SA[i].t[j]), pb = SB[j].c->PointAt(SB[j].t[i]);
            X[i][j] = 0.5 * (pa + pb);
        }
    // The Gordon surface at grid points (fitted below).
    auto gordon = [&](const std::vector<double>& us, const std::vector<double>& vs) {
        std::vector<std::vector<ON_3dPoint>> Pa, Pb;  // Pa[i][k]: A_i at us[k]; Pb[j][l]: B_j at vs[l]
        for (const Strand& st : SA) Pa.push_back(st.pointsAt(us, U));
        for (const Strand& st : SB) Pb.push_back(st.pointsAt(vs, V));
        std::vector<std::vector<double>> wu, wv;
        for (double u : us) wu.push_back(splineWeights(U, u));
        for (double v : vs) wv.push_back(splineWeights(V, v));
        std::vector<std::vector<ON_3dPoint>> Q(us.size(), std::vector<ON_3dPoint>(vs.size()));
        for (size_t k = 0; k < us.size(); ++k)
            for (size_t l = 0; l < vs.size(); ++l) {
                ON_3dVector s(0, 0, 0);
                for (size_t i = 0; i < SA.size(); ++i) s += wv[l][i] * ON_3dVector(Pa[i][k]);
                for (size_t j = 0; j < SB.size(); ++j) s += wu[k][j] * ON_3dVector(Pb[j][l]);
                for (size_t i = 0; i < SA.size(); ++i)
                    for (size_t j = 0; j < SB.size(); ++j) s -= wv[l][i] * wu[k][j] * ON_3dVector(X[i][j]);
                Q[k][l] = ON_3dPoint(s);
            }
        return Q;
    };
    // Knots: the crossings, plus the curves' own knots carried over to the shared parameter (so curves
    // that keep their form fit exactly); then spans are split where rows of the surface, fitted as
    // curves, miss it by more than tol / 4.
    auto samples = [](const std::vector<double>& breaks, int per) {
        std::vector<double> g;
        for (size_t j = 0; j + 1 < breaks.size(); ++j)
            for (int k = 0; k < per; ++k) g.push_back(breaks[j] + (breaks[j + 1] - breaks[j]) * k / per);
        g.push_back(breaks.back());
        return g;
    };
    auto breaksFor = [&](const std::vector<Strand>& ss, const std::vector<double>& at) {
        std::vector<double> b(at.begin(), at.end());
        for (const Strand& st : ss) {
            std::vector<double> k(size_t(std::max(st.c->SpanCount(), 0) + 1));
            if (k.size() > 1 && st.c->GetSpanVector(k.data()))
                for (double t : k)
                    if (t > st.t.front() && t < st.t.back()) b.push_back(st.uOf(t, at));
        }
        std::sort(b.begin(), b.end());
        std::vector<double> out;
        for (double x : b)
            if (out.empty() || x - out.back() > 1e-6) out.push_back(x);
        out.back() = 1;
        out.front() = 0;
        return out;
    };
    auto refine = [&](std::vector<double> breaks, const std::vector<double>& across, bool alongU) {
        std::vector<double> lines;
        for (size_t i = 0; i < across.size(); ++i) {
            lines.push_back(across[i]);
            if (i + 1 < across.size()) lines.push_back(0.5 * (across[i] + across[i + 1]));
        }
        for (int round = 0; round < 10 && breaks.size() < 300; ++round) {
            const auto ts = samples(breaks, 6);
            std::vector<double> mids;
            for (size_t k = 1; k < ts.size(); ++k) mids.push_back(0.5 * (ts[k - 1] + ts[k]));
            const auto Q = alongU ? gordon(ts, lines) : gordon(lines, ts);
            const auto M = alongU ? gordon(mids, lines) : gordon(lines, mids);
            std::vector<bool> bad(breaks.size() - 1, false);
            bool any = false;
            for (size_t l = 0; l < lines.size(); ++l) {
                std::vector<ON_3dPoint> row;
                for (size_t k = 0; k < ts.size(); ++k) row.push_back(alongU ? Q[k][l] : Q[l][k]);
                auto c = fitCurveToSamplesWithBreaks(ts, row, breaks, 3);
                if (!c) return breaks;
                for (size_t k = 0; k < mids.size(); ++k)
                    if (c->PointAt(mids[k]).DistanceTo(alongU ? M[k][l] : M[l][k]) > 0.25 * tol) {
                        bad[k / 6] = true;  // six samples per span
                        any = true;
                    }
            }
            if (!any) break;
            std::vector<double> next;
            for (size_t j = 0; j + 1 < breaks.size(); ++j) {
                next.push_back(breaks[j]);
                if (bad[j]) next.push_back(0.5 * (breaks[j] + breaks[j + 1]));
            }
            next.push_back(breaks.back());
            breaks = std::move(next);
        }
        return breaks;
    };
    // Start from the curves' own knots, or from the crossings alone; keep whichever needs fewer knots
    // (own knots win when the curves are simple, e.g. four edges: the fit is then exact; many curves
    // with knots in different places would pile up knots).
    auto best = [&](const std::vector<Strand>& ss, const std::vector<double>& at, const std::vector<double>& across, bool alongU) {
        auto own = refine(breaksFor(ss, at), across, alongU);
        auto plain = refine(at, across, alongU);
        return own.size() <= plain.size() ? own : plain;
    };
    std::vector<double> bu = best(SA, U, V, true), bv = best(SB, V, U, false);
    std::unique_ptr<ON_NurbsSurface> srf;
    for (int round = 0; round < 3; ++round) {
        const auto us = samples(bu, 6), vs = samples(bv, 6);
        srf = fitSurfaceToGridWithBreaks(us, vs, gordon(us, vs), bu, bv, 3);
        if (!srf) break;
        std::vector<double> mu, mv;
        for (size_t k = 1; k < us.size(); ++k) mu.push_back(0.5 * (us[k - 1] + us[k]));
        for (size_t l = 1; l < vs.size(); ++l) mv.push_back(0.5 * (vs[l - 1] + vs[l]));
        const auto Q = gordon(mu, mv);
        double worst = 0;
        for (size_t k = 0; k < mu.size(); ++k)
            for (size_t l = 0; l < mv.size(); ++l) worst = std::max(worst, srf->PointAt(mu[k], mv[l]).DistanceTo(Q[k][l]));
        if (worst <= 0.5 * tol || bu.size() > 300 || bv.size() > 300) break;
        auto halve = [](const std::vector<double>& b) {
            std::vector<double> n;
            for (size_t j = 0; j + 1 < b.size(); ++j) n.push_back(b[j]), n.push_back(0.5 * (b[j] + b[j + 1]));
            n.push_back(b.back());
            return n;
        };
        bu = halve(bu), bv = halve(bv);
    }
    if (!srf) {
        out.why = "The surface could not be fitted.";
        return out;
    }
    // How far the curves lie from the surface.
    for (size_t i = 0; i < SA.size(); ++i) {
        std::vector<double> us;
        for (int k = 0; k <= 100; ++k) us.push_back(k / 100.0);
        const auto pts = SA[i].pointsAt(us, U);
        for (size_t k = 0; k < pts.size(); ++k) {
            double u = us[k], v = V[i];
            out.deviation = std::max(out.deviation, nearestOnSurfaceSeeded(*srf, pts[k], u, v));
        }
    }
    for (size_t j = 0; j < SB.size(); ++j) {
        std::vector<double> vs;
        for (int k = 0; k <= 100; ++k) vs.push_back(k / 100.0);
        const auto pts = SB[j].pointsAt(vs, V);
        for (size_t k = 0; k < pts.size(); ++k) {
            double u = U[j], v = vs[k];
            out.deviation = std::max(out.deviation, nearestOnSurfaceSeeded(*srf, pts[k], u, v));
        }
    }
    out.brep.reset(ON_Brep::New());
    ON_Surface* raw = srf.release();
    if (!out.brep->Create(raw)) {
        delete raw;
        out.brep.reset();
        out.why = "The surface is not valid.";
    }
    return out;
}

}  // namespace dn
