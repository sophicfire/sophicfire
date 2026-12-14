// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Loft.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "core/CurveMath.h"
#include "core/DivideCreases.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// The middle of a curve: the average of evenly spread points along its parameter.
ON_3dPoint middleOf(const ON_NurbsCurve& c)
{
    ON_3dVector sum(0, 0, 0);
    for (int j = 0; j < 64; ++j) sum += ON_3dVector(c.PointAt(c.Domain().ParameterAt(j / 64.0)));
    return ON_3dPoint(sum / 64.0);
}

// How differently two curves run, each seen from its own middle (so sections far apart sideways are
// compared by shape, not by where they are): the sum of distances between points at the same fraction.
double sampleDistance(const ON_NurbsCurve& a, const ON_3dPoint& ca, const ON_NurbsCurve& b, const ON_3dPoint& cb)
{
    double d = 0;
    for (int j = 0; j <= 16; ++j) {
        const double f = j / 16.0;
        d += ((a.PointAt(a.Domain().ParameterAt(f)) - ca) - (b.PointAt(b.Domain().ParameterAt(f)) - cb)).Length();
    }
    return d;
}

// Distinct interior knot values with their largest multiplicity over all curves.
std::vector<std::pair<double, int>> mergedKnots(const std::vector<ON_NurbsCurve>& cs)
{
    std::vector<std::pair<double, int>> out;
    for (const ON_NurbsCurve& c : cs) {
        const int n = c.KnotCount();
        const double lo = c.m_knot[c.m_order - 2], hi = c.m_knot[n - c.m_order + 1];
        for (int i = 0; i < n;) {
            int j = i;
            while (j < n && std::abs(c.m_knot[j] - c.m_knot[i]) <= 1e-10) ++j;
            const double v = c.m_knot[i];
            const int m = j - i;
            i = j;
            if (v <= lo + 1e-10 || v >= hi - 1e-10) continue;  // ends
            auto it = std::find_if(out.begin(), out.end(), [v](const auto& p) { return std::abs(p.first - v) <= 1e-10; });
            if (it == out.end()) out.push_back({v, m});
            else it->second = std::max(it->second, m);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

int multiplicity(const ON_NurbsCurve& c, double v)
{
    int m = 0;
    for (int i = 0; i < c.KnotCount(); ++i)
        if (std::abs(c.m_knot[i] - v) <= 1e-10) ++m;
    return m;
}

// B-spline basis functions N_{i,p}(t) for a full knot vector (all of them, i = 0 .. n-1).
std::vector<double> basis(const std::vector<double>& U, int p, double t)
{
    const int n = int(U.size()) - p - 1;
    std::vector<double> N(U.size() - 1, 0.0);
    // Degree 0, with the last non-empty span closed at its end.
    int last = -1;
    for (int i = 0; i + 1 < int(U.size()); ++i)
        if (U[i] < U[i + 1]) last = i;
    for (int i = 0; i + 1 < int(U.size()); ++i)
        N[size_t(i)] = (U[i] <= t && t < U[i + 1]) || (i == last && t == U[i + 1]) ? 1.0 : 0.0;
    for (int d = 1; d <= p; ++d)
        for (int i = 0; i + d + 1 < int(U.size()); ++i) {
            double a = 0, b = 0;
            if (U[i + d] > U[i]) a = (t - U[i]) / (U[i + d] - U[i]) * N[size_t(i)];
            if (U[i + d + 1] > U[i + 1]) b = (U[i + d + 1] - t) / (U[i + d + 1] - U[i + 1]) * N[size_t(i + 1)];
            N[size_t(i)] = a + b;
        }
    N.resize(size_t(n));
    return N;
}

// A control point in homogeneous form (w x, w y, w z, w), added and scaled component by component
// (ON_4dPoint's own arithmetic treats the weight specially, which interpolation must not).
struct H {
    double v[4] = {0, 0, 0, 0};
    H() = default;
    explicit H(const ON_4dPoint& p) : v{p.x, p.y, p.z, p.w} {}
    ON_4dPoint point() const { return ON_4dPoint(v[0], v[1], v[2], v[3]); }
};
H operator-(const H& a, const H& b)
{
    H r;
    for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] - b.v[i];
    return r;
}
H operator*(double f, const H& a)
{
    H r;
    for (int i = 0; i < 4; ++i) r.v[i] = f * a.v[i];
    return r;
}

// Solves A X = B for several right-hand sides (Gauss-Jordan elimination with partial pivoting).
bool solve(std::vector<std::vector<double>> A, std::vector<std::vector<H>>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-14) return false;
        std::swap(A[c], A[piv]);
        for (auto& col : B) std::swap(col[c], col[piv]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c) continue;
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            for (auto& col : B) col[r] = col[r] - f * col[c];
        }
    }
    for (auto& col : B)
        for (size_t r = 0; r < n; ++r) col[r] = (1.0 / A[r][r]) * col[r];
    return true;
}

ON_3dPoint euclid(const ON_4dPoint& p) { return ON_3dPoint(p.x / p.w, p.y / p.w, p.z / p.w); }


// N-G2: a closed curve as a periodic uniform cubic through `m` points spread evenly along it (by chord length from a
// finer sampling), starting at its start. Fast (the system is solved by a few dozen sweeps), unlike a least-squares
// rebuild. `dev`: the largest distance, between the points, from the curve. Null for an open curve.
std::unique_ptr<ON_NurbsCurve> periodicThrough(const ON_Curve& c, int m, double& dev)
{
    if (!c.IsClosed() || m < 4) return nullptr;
    const ON_Interval d = c.Domain();
    // Sampled span by span (batch 34B, gap 4): a chain of pieces keeps each piece's own domain, a blend's often a
    // thousandth of a line's, so samples evenly spread over the whole domain would step over the blends (the fit then
    // cut the rounded corners off, a few metres off on a tower's plan).
    const int spans = std::max(1, c.SpanCount());
    std::vector<double> sv(size_t(spans) + 1);
    if (!c.GetSpanVector(sv.data())) sv = {d.Min(), d.Max()};
    const int per = std::max(8, (16 * m + int(sv.size()) - 2) / int(sv.size() - 1));
    std::vector<double> par;
    for (size_t k = 0; k + 1 < sv.size(); ++k)
        for (int i = 0; i < per; ++i) par.push_back(sv[k] + (sv[k + 1] - sv[k]) * i / per);
    par.push_back(d.Max());
    const int fine = int(par.size()) - 1;
    std::vector<ON_3dPoint> f(size_t(fine) + 1);
    std::vector<double> len(size_t(fine) + 1, 0.0);
    for (int i = 0; i <= fine; ++i) {
        f[size_t(i)] = c.PointAt(par[size_t(i)]);
        if (i) len[size_t(i)] = len[size_t(i - 1)] + f[size_t(i)].DistanceTo(f[size_t(i - 1)]);
    }
    const double L = len.back();
    if (!(L > 0)) return nullptr;
    // The parameter at a length along it (linear between the fine samples).
    auto paramAt = [&](double l) {
        const auto it = std::lower_bound(len.begin(), len.end(), l);
        const size_t k = std::clamp<size_t>(size_t(it - len.begin()), 1, size_t(fine));
        const double a = len[k - 1], b = len[k];
        const double w = b > a ? (l - a) / (b - a) : 0;
        return par[k - 1] + w * (par[k] - par[k - 1]);
    };
    std::vector<ON_3dPoint> Q(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i) Q[size_t(i)] = c.PointAt(paramAt(L * i / m));
    // (P[j] + 4 P[j+1] + P[j+2]) / 6 = Q[j], indices round the loop: Gauss-Seidel halves the error each sweep.
    std::vector<ON_3dPoint> P(static_cast<size_t>(m));
    for (int i = 0; i < m; ++i) P[size_t((i + 1) % m)] = Q[size_t(i)];
    for (int sweep = 0; sweep < 60; ++sweep)
        for (int j = 0; j < m; ++j) {
            const ON_3dPoint& a = P[size_t(j)];
            const ON_3dPoint& b = P[size_t((j + 2) % m)];
            P[size_t((j + 1) % m)] = (6.0 * Q[size_t(j)] - a - b) / 4.0;
        }
    auto n = std::make_unique<ON_NurbsCurve>(3, false, 4, m + 3);
    for (int i = 0; i < m + 3; ++i) n->SetCV(i, P[size_t(i % m)]);
    for (int k = 0; k < n->KnotCount(); ++k) n->m_knot[k] = double(k - 2);
    // How far it strays: from points between the ones it goes through to the curve's nearest point.
    dev = 0;
    for (int i = 0; i < m; ++i)
        for (double f : {0.25, 0.5, 0.75}) {
            const ON_3dPoint q = n->PointAt(i + f);
            // Newton from the parameter that far along the curve (it is near): the foot of q on the curve.
            double t = paramAt(L * (i + f) / m);
            for (int it = 0; it < 8; ++it) {
                ON_3dPoint P;
                ON_3dVector D, DD;
                if (!c.Ev2Der(t, P, D, DD)) break;
                const double g = (P - q) * D, h = D * D + (P - q) * DD;
                if (!(std::abs(h) > 1e-300)) break;
                t = std::clamp(t - g / h, d.Min(), d.Max());
            }
            dev = std::max(dev, q.DistanceTo(c.PointAt(t)));
        }
    return n;
}

// A smooth section with `points` control points within `dev` of it: closed ones by periodicThrough, open ones rebuilt.
std::unique_ptr<ON_Curve> smoothSection(const ON_Curve& c, int points, double& dev)
{
    if (c.IsClosed()) return periodicThrough(c, points, dev);
    if (points > 64) return nullptr;  // the least-squares rebuild is slow beyond that
    std::string why;
    return rebuildCurve(c, points, 3, false, dev, why);
}

}  // namespace

const char* loftStyleName(LoftStyle s)
{
    switch (s) {
    case LoftStyle::Normal: return "Normal";
    case LoftStyle::Straight: return "Straight";
    case LoftStyle::Loose: return "Loose";
    case LoftStyle::Tight: return "Tight";
    case LoftStyle::Uniform: return "Uniform";
    case LoftStyle::Developable: return "Developable";
    }
    return "Normal";
}

LoftStyle nextLoftStyle(LoftStyle s)
{
    switch (s) {
    case LoftStyle::Normal: return LoftStyle::Loose;
    case LoftStyle::Loose: return LoftStyle::Tight;
    case LoftStyle::Tight: return LoftStyle::Straight;
    case LoftStyle::Straight: return LoftStyle::Developable;
    case LoftStyle::Developable: return LoftStyle::Uniform;
    case LoftStyle::Uniform: return LoftStyle::Normal;
    }
    return LoftStyle::Normal;
}

std::vector<size_t> spatialOrder(const std::vector<const ON_Curve*>& curves)
{
    const size_t n = curves.size();
    std::vector<size_t> order;
    if (n == 0) return order;
    std::vector<ON_3dPoint> c(n);
    ON_3dPoint mean(0, 0, 0);
    for (size_t i = 0; i < n; ++i) {
        c[i] = curves[i]->BoundingBox().Center();
        mean += c[i] / double(n);
    }
    // Start at the section farthest from the middle of them all, then always the nearest left.
    size_t start = 0;
    for (size_t i = 1; i < n; ++i)
        if (c[i].DistanceTo(mean) > c[start].DistanceTo(mean) + 1e-9) start = i;
    std::vector<bool> used(n, false);
    order.push_back(start);
    used[start] = true;
    while (order.size() < n) {
        size_t best = n;
        for (size_t i = 0; i < n; ++i)
            if (!used[i] && (best == n || c[i].DistanceTo(c[order.back()]) < c[best].DistanceTo(c[order.back()]))) best = i;
        order.push_back(best);
        used[best] = true;
    }
    return order;
}

bool matchSections(const std::vector<const ON_Curve*>& sections, std::vector<ON_NurbsCurve>& cs, std::string& error, const SeamControl* sc)
{
    const size_t K = sections.size();
    if (K < 1) {
        error = "No curves.";
        return false;
    }
    const bool loops = sections[0]->IsClosed();
    for (const ON_Curve* c : sections)
        if (c->IsClosed() != loops) {
            error = "The curves must be all closed or all open.";
            return false;
        }

    // 1. NURBS forms, clamped, turned and (closed ones) re-seamed to follow the previous section.
    cs.assign(K, ON_NurbsCurve());
    for (size_t k = 0; k < K; ++k) {
        if (!sections[k]->GetNurbForm(cs[k])) {
            error = "A curve could not be used.";
            return false;
        }
        if (cs[k].IsPeriodic()) {
            cs[k].ClampEnd(2);
        }
        cs[k].SetDomain(0.0, 1.0);
    }
    // A closed curve's seam moved to the point of it nearest `target` (a polyline's at its nearest corner, not part way
    // along a side: a new corner there would leave the sections with different corner counts).
    auto reseam = [&](ON_NurbsCurve& x, const ON_3dPoint& target) {
        double t = closestParameter(x, target);
        if (x.Degree() == 1) {
            double best = t, gap = 1e300;
            for (int i = 0; i < x.KnotCount(); ++i)
                if (std::abs(x.Knot(i) - t) < gap) gap = std::abs(x.Knot(i) - t), best = x.Knot(i);
            t = best;
        }
        if (t > x.Domain().Min() + 1e-12 && t < x.Domain().Max() - 1e-12) x.ChangeClosedCurveSeam(t);
        x.SetDomain(0.0, 1.0);
    };
    auto given = [&](size_t k) { return sc && k < sc->seams.size() && sc->seams[k].IsValid(); };
    auto flipped = [&](size_t k) { return sc && k < sc->flip.size() && sc->flip[k]; };
    auto turn = [](ON_NurbsCurve& x) {
        x.Reverse();
        x.SetDomain(0.0, 1.0);
    };
    // The first section (and every one when the seams are left natural): only what the user gave.
    for (size_t k = 0; k < K; ++k) {
        if (k > 0 && !(sc && sc->natural)) break;
        if (loops && given(k)) reseam(cs[k], sc->seams[k]);
        if (flipped(k)) turn(cs[k]);
    }
    for (size_t k = 1; k < K && !(sc && sc->natural); ++k) {
        ON_NurbsCurve& c = cs[k];
        const ON_NurbsCurve& prev = cs[k - 1];
        const ON_3dPoint cm = middleOf(c), pm = middleOf(prev);
        if (loops) {
            // The seam goes where this curve is on the same side of its middle as the previous one's
            // start is of its own middle (or where the user put it).
            const ON_3dPoint target = given(k) ? sc->seams[k] : cm + (prev.PointAtStart() - pm);
            ON_NurbsCurve fwd = c, rev = c;
            rev.Reverse();
            reseam(fwd, target);
            reseam(rev, target);
            const bool forward = sampleDistance(fwd, cm, prev, pm) <= sampleDistance(rev, cm, prev, pm);
            c = forward != flipped(k) ? fwd : rev;
        } else {
            const ON_3dVector s0 = c.PointAtStart() - cm, e0 = c.PointAtEnd() - cm;
            const ON_3dVector ps = prev.PointAtStart() - pm, pe = prev.PointAtEnd() - pm;
            const bool reverse = (s0 - pe).Length() + (e0 - ps).Length() < (s0 - ps).Length() + (e0 - pe).Length();
            if (reverse != flipped(k)) turn(c);
        }
    }

    // Polylines with as many corners each: matched corner to corner (knots by corner index), so their corners line up
    // as one structure line each (the user, 2026-11-15: lofted rectangles of different proportions showed each corner
    // twice, their corners at different fractions of their length).
    bool polylines = true;
    for (const auto& c : cs) polylines = polylines && c.Degree() == 1 && !c.IsRational() && c.CVCount() == cs[0].CVCount();
    if (polylines && cs[0].CVCount() >= 2)
        for (auto& c : cs) {
            const int kc = c.KnotCount();
            for (int i = 0; i < kc; ++i) c.m_knot[i] = double(i) / double(kc - 1);
        }

    // 2. Compatible: one degree, all rational or none, one knot vector.
    int degree = 1;
    bool rational = false;
    for (const auto& c : cs) {
        degree = std::max(degree, c.Degree());
        rational = rational || c.IsRational();
    }
    for (auto& c : cs) {
        if (c.Degree() < degree) c.IncreaseDegree(degree);
        if (rational) c.MakeRational();
    }
    for (const auto& [v, m] : mergedKnots(cs))
        for (auto& c : cs) {
            // InsertKnot takes the multiplicity the knot should end up with (existing ones included).
            if (multiplicity(c, v) < m) c.InsertKnot(v, m);
        }
    const int n = cs[0].CVCount();
    for (const auto& c : cs)
        if (c.CVCount() != n || c.Order() != cs[0].Order()) {
            error = "The curves could not be matched up.";
            return false;
        }

    return true;
}

LoftResult loftMatched(const std::vector<ON_NurbsCurve>& cs, LoftStyle style, bool closed)
{
    LoftResult out;
    const size_t K = cs.size();
    if (K < 2) {
        out.error = "Select at least two curves.";
        return out;
    }
    if (closed && K < 3) {
        out.error = "Closed needs at least three curves.";
        return out;
    }
    const int n = cs[0].CVCount();
    const bool rational = cs[0].IsRational();
    // 3. Across the sections: for each column of control points, the points to pass through.
    std::vector<std::vector<H>> Q(static_cast<size_t>(n), std::vector<H>(K));
    for (size_t k = 0; k < K; ++k)
        for (int i = 0; i < n; ++i) {
            ON_4dPoint p;
            cs[k].GetCV(i, p);
            if (!rational) p.w = 1;
            Q[size_t(i)][k] = H(p);
        }

    int q = 1;
    std::vector<double> V;                          // ON knots across
    std::vector<std::vector<H>> P = Q;              // control points across, per column
    // Spacing across the sections: by chord length (Normal), its square root (Tight) or even (Uniform).
    auto spacing = [&](std::vector<double>& t) {
        t.assign(K, 0.0);
        for (size_t k = 1; k < K; ++k) {
            double d = 0;
            for (int i = 0; i < n; ++i) d += euclid(Q[size_t(i)][k].point()).DistanceTo(euclid(Q[size_t(i)][k - 1].point()));
            d /= n;
            if (style == LoftStyle::Tight) d = std::sqrt(d);
            if (style == LoftStyle::Uniform) d = 1.0;
            t[k] = t[k - 1] + d;
        }
    };
    if (style == LoftStyle::Loose && !closed) {
        // The sections' control points are the surface's, evenly spaced knots: it passes through the first and last only.
        q = int(std::min<size_t>(3, K - 1));
        std::vector<double> U(size_t(q + 1), 0.0);
        const int inner = int(K) - q - 1;
        for (int j = 1; j <= inner; ++j) U.push_back(double(j) / (inner + 1));
        for (int i = 0; i <= q; ++i) U.push_back(1.0);
        V.assign(U.begin() + 1, U.end() - 1);
        for (size_t k = 0; k < K; ++k) {  // each section's place: its control point's Greville value
            double g = 0;
            for (int i = 1; i <= q; ++i) g += U[k + size_t(i)];
            out.params.push_back(g / q);
        }
    } else if (style == LoftStyle::Loose) {
        // Closed: a periodic cubic with the sections' control points as its own, evenly spaced.
        q = 3;
        for (auto& col : P) {
            std::vector<H> D;
            for (size_t m = 0; m < K + 3; ++m) D.push_back(col[m % K]);
            col = D;
        }
        for (int j = 0; j < int(K) + 5; ++j) V.push_back(double(j - 2));
        for (size_t k = 0; k < K; ++k) out.params.push_back(double(k) + 1.0);
    } else if (style == LoftStyle::Straight) {
        q = 1;
        const size_t m = closed ? K + 1 : K;
        for (size_t j = 0; j < m; ++j) V.push_back(double(j));
        for (size_t k = 0; k < K; ++k) out.params.push_back(double(k));
        if (closed)
            for (auto& col : P) col.push_back(col[0]);
    } else if (!closed && K >= 3) {
        // A cubic with a knot at each section (so each section is a structure line, and the surface passes through it),
        // its ends bending freely (no second derivative there): K + 2 control points across.
        q = 3;
        std::vector<double> t;
        spacing(t);
        if (t[K - 1] <= 0) {
            out.error = "The curves lie on top of each other.";
            return out;
        }
        for (double& x : t) x /= t[K - 1];
        out.params = t;
        std::vector<double> U = {0, 0, 0, 0};
        for (size_t k = 1; k + 1 < K; ++k) U.push_back(t[k]);
        for (int i = 0; i < 4; ++i) U.push_back(1.0);
        const size_t m = K + 2;  // control points across
        std::vector<std::vector<double>> A(m, std::vector<double>(m, 0.0));
        // Row 0: C''(0) = 0, i.e. (P1 - P0) / u4 = (P2 - P1) / u5.
        A[0][0] = 1 / U[4], A[0][1] = -1 / U[4] - 1 / U[5], A[0][2] = 1 / U[5];
        for (size_t k = 0; k < K; ++k) {
            const auto b = basis(U, 3, t[k]);
            for (size_t j = 0; j < m && j < b.size(); ++j) A[k + 1][j] = b[j];
        }
        // Last row: the same at the end, measured from 1.
        const size_t last = U.size() - 1;
        const double d4 = 1 - U[last - 4], d5 = 1 - U[last - 5];
        A[m - 1][m - 1] = 1 / d4, A[m - 1][m - 2] = -1 / d4 - 1 / d5, A[m - 1][m - 3] = 1 / d5;
        for (auto& col : P) {
            std::vector<H> rhs(m);
            for (size_t k = 0; k < K; ++k) rhs[k + 1] = col[k];
            col = rhs;
        }
        if (!solve(A, P)) {
            out.error = "The surface could not be fitted through the curves.";
            return out;
        }
        V.assign(U.begin() + 1, U.end() - 1);
    } else if (!closed) {
        q = int(std::min<size_t>(3, K - 1));
        // Parameters by average chord length over the columns.
        std::vector<double> t(K, 0.0);
        for (size_t k = 1; k < K; ++k) {
            double d = 0;
            for (int i = 0; i < n; ++i) d += euclid(Q[size_t(i)][k].point()).DistanceTo(euclid(Q[size_t(i)][k - 1].point()));
            t[k] = t[k - 1] + d / n;
        }
        if (t[K - 1] <= 0) {
            out.error = "The curves lie on top of each other.";
            return out;
        }
        for (double& x : t) x /= t[K - 1];
        out.params = t;
        // Knots by averaging the parameters.
        std::vector<double> U(size_t(q + 1), 0.0);
        for (size_t j = 1; j + q < K; ++j) {
            double s = 0;
            for (size_t i = j; i < j + size_t(q); ++i) s += t[i];
            U.push_back(s / q);
        }
        for (int i = 0; i <= q; ++i) U.push_back(1.0);
        std::vector<std::vector<double>> A(K);
        for (size_t k = 0; k < K; ++k) A[k] = basis(U, q, t[k]);
        if (!solve(A, P)) {
            out.error = "The surface could not be fitted through the curves.";
            return out;
        }
        V.assign(U.begin() + 1, U.end() - 1);
    } else {
        // Closed and smooth: a periodic cubic with evenly spaced knots, through section k at v = k:
        // (C[k-1] + 4 C[k] + C[k+1]) / 6 = Q[k], round the ring.
        q = 3;
        std::vector<std::vector<double>> A(K, std::vector<double>(K, 0.0));
        for (size_t k = 0; k < K; ++k) {
            A[k][(k + K - 1) % K] += 1.0 / 6;
            A[k][k] += 4.0 / 6;
            A[k][(k + 1) % K] += 1.0 / 6;
        }
        if (!solve(A, P)) {
            out.error = "The surface could not be fitted through the curves.";
            return out;
        }
        // Control points D[m] = C[(m - 1) mod K] for m = 0 .. K + 2; knots -2 .. K + 2.
        for (auto& col : P) {
            std::vector<H> D;
            for (size_t m = 0; m < K + 3; ++m) D.push_back(col[(m + K - 1) % K]);
            col = D;
        }
        for (int j = 0; j < int(K) + 5; ++j) V.push_back(double(j - 2));
        for (size_t k = 0; k < K; ++k) out.params.push_back(double(k));
    }

    // 4. The surface: u along the sections, v across them.
    const int mv = int(P[0].size());
    auto* srf = new ON_NurbsSurface(3, rational, cs[0].Order(), q + 1, n, mv);
    for (int i = 0; i < cs[0].KnotCount(); ++i) srf->m_knot[0][i] = cs[0].m_knot[i];
    for (int j = 0; j < int(V.size()); ++j) srf->m_knot[1][j] = V[size_t(j)];
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < mv; ++j) {
            const ON_4dPoint p = P[size_t(i)][size_t(j)].point();
            if (rational) srf->SetCV(i, j, p);
            else srf->SetCV(i, j, ON_3dPoint(p.x / p.w, p.y / p.w, p.z / p.w));
        }
    if (!srf->IsValid()) {
        delete srf;
        out.error = "The surface is not valid.";
        return out;
    }
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* s = srf;
    if (!brep->Create(s) || !brep->IsValid()) {
        delete s;
        out.error = "The surface could not be made.";
        return out;
    }
    out.brep = std::move(brep);
    return out;
}

namespace {

// det(A'(s), B'(t), B(t) - A(s)), each unit: zero where the ruling from A(s) to B(t) keeps one tangent plane.
double developableDet(const ON_NurbsCurve& A, const ON_NurbsCurve& B, double s, double t)
{
    ON_3dPoint a, b;
    ON_3dVector da, db;
    A.Ev1Der(s, a, da);
    B.Ev1Der(t, b, db);
    ON_3dVector r = b - a;
    if (!da.Unitize() || !db.Unitize() || !r.Unitize()) return 0;
    return ON_TripleProduct(da, db, r);
}

}  // namespace

std::unique_ptr<ON_NurbsSurface> developableBetween(const ON_NurbsCurve& A, const ON_NurbsCurve& B, double tol, std::string& error)
{
    const double s0 = A.Domain().Min(), s1 = A.Domain().Max(), t0 = B.Domain().Min(), t1 = B.Domain().Max();
    // Curves in one plane (or a point for one of them, a cone): every ruling keeps the plane; the straight loft.
    double most = 0;
    for (int i = 0; i <= 16; ++i)
        for (int j = 0; j <= 16; ++j)
            most = std::max(most, std::abs(developableDet(A, B, s0 + (s1 - s0) * i / 16, t0 + (t1 - t0) * j / 16)));
    const bool flat = most < 1e-9 || B.BoundingBox().Diagonal().Length() <= tol || A.BoundingBox().Diagonal().Length() <= tol;
    const int N = 96, M = 400;
    std::vector<double> ss, ts;
    double tPrev = t0;
    for (int i = 0; i <= N; ++i) {
        const double s = s0 + (s1 - s0) * i / N;
        double t = t0 + (t1 - t0) * i / N;
        if (!flat) {
            // The root of det in t nearest the last one, not going back (rulings must not cross).
            double best = std::nan(""), bestGap = 1e300;
            const double lo = i == 0 ? t0 : tPrev;
            double ta = lo, fa = developableDet(A, B, s, ta);
            if (std::abs(fa) < 1e-12) best = ta, bestGap = 0;
            for (int j = 1; j <= M && bestGap > 0; ++j) {
                const double tb = lo + (t1 - lo) * j / M;
                const double fb = developableDet(A, B, s, tb);
                if (std::abs(fb) < 1e-12) {  // a root right on a sample (the curves' ends)
                    best = tb, bestGap = std::abs(tb - tPrev);
                    break;
                }
                if ((fa < 0) != (fb < 0)) {
                    double x0 = ta, x1 = tb, f0 = fa;
                    for (int it = 0; it < 60; ++it) {
                        const double xm = 0.5 * (x0 + x1), fm = developableDet(A, B, s, xm);
                        if ((f0 < 0) != (fm < 0)) x1 = xm;
                        else x0 = xm, f0 = fm;
                    }
                    const double root = 0.5 * (x0 + x1);
                    if (std::abs(root - tPrev) < bestGap) best = root, bestGap = std::abs(root - tPrev);
                    break;  // the first one past the last ruling
                }
                ta = tb, fa = fb;
            }
            if (std::isnan(best)) {
                error = "The curves have no developable surface between them (no ruling keeps one tangent plane there).";
                return nullptr;
            }
            t = best;
        }
        ss.push_back(s);
        ts.push_back(t);
        tPrev = t;
    }
    if (!flat && ts.back() - ts.front() < 0.5 * (t1 - t0)) {
        error = "The rulings between these curves do not run from end to end.";
        return nullptr;
    }
    // Both rails fitted with the same knots and control point count: a ruled surface across. More points until both lie
    // within tol of the curves.
    std::vector<ON_3dPoint> pa, pb;
    for (int i = 0; i <= N; ++i) pa.push_back(A.PointAt(ss[size_t(i)])), pb.push_back(B.PointAt(ts[size_t(i)]));
    for (int P = std::max(8, A.CVCount()); P <= 96; P *= 2) {
        auto ea = fitCurveToSamples(ss, pa, P, 3), eb = fitCurveToSamples(ss, pb, P, 3);
        if (!ea || !eb) break;
        double dev = 0;
        for (int i = 0; i < N; ++i) {
            const double m = 0.5 * (ss[size_t(i)] + ss[size_t(i + 1)]);
            dev = std::max(dev, ea->PointAt(m).DistanceTo(A.PointAt(closestParameter(A, ea->PointAt(m)))));
            dev = std::max(dev, eb->PointAt(m).DistanceTo(B.PointAt(closestParameter(B, eb->PointAt(m)))));
        }
        if (dev > tol && P * 2 <= 96) continue;
        auto srf = std::make_unique<ON_NurbsSurface>(3, false, ea->Order(), 2, ea->CVCount(), 2);
        for (int i = 0; i < ea->KnotCount(); ++i) srf->m_knot[0][i] = ea->m_knot[i];
        srf->m_knot[1][0] = 0, srf->m_knot[1][1] = 1;
        for (int i = 0; i < ea->CVCount(); ++i) {
            ON_3dPoint p, q;
            ea->GetCV(i, p);
            eb->GetCV(i, q);
            srf->SetCV(i, 0, p);
            srf->SetCV(i, 1, q);
        }
        if (!srf->IsValid()) break;
        return srf;
    }
    error = "The developable surface could not be fitted.";
    return nullptr;
}

bool sectionsHaveCorners(const std::vector<const ON_Curve*>& sections)
{
    for (const ON_Curve* c : sections) {
        if (!c) continue;
        const ON_Interval d = c->Domain();
        double t = 0;
        // Tangent breaks along it (and, closed, across its seam).
        if (c->GetNextDiscontinuity(ON::continuity::G1_locus_continuous, d.Min(), d.Max(), &t)) return true;
    }
    return false;
}

// N-G2: smooth sections rebuilt as smooth cubic curves within `within` (each time: they are rebuilt twice), all with as
// many control points (so one knot vector). For sections that will not match up as they are (sphere sections from an
// intersection: smooth chains of 30 to 60 cubic pieces, each section's breaks elsewhere; wd04), and for smooth sections
// whose loft still bends sharply (ellipses, made of arcs whose weights no longer line up once their seams are matched:
// Loft then split the surface "at the sections' corners" though they have none). False when they have corners or
// cannot be. `most`: at most this many control points round (512 at most). `out`: matched, seams lined up (loft them
// with natural seams); `points` and `deviation` (the two rebuilds' largest distances added: at most that far from the
// sections) when asked.
bool smoothMatched(const std::vector<const ON_Curve*>& sections, const SeamControl* seams, double within, int most,
                   std::vector<ON_NurbsCurve>& out, int* pointsOut, double* deviationOut)
{
    if (sectionsHaveCorners(sections)) return false;
    std::vector<std::unique_ptr<ON_Curve>> rebuilt;
    int points = 8;
    double dev1 = 0;
    while (points * 2 <= std::min(most, 512) && rebuilt.size() != sections.size()) {
        points *= 2;
        rebuilt.clear();
        dev1 = 0;
        for (const ON_Curve* c : sections) {
            double dev = 0;
            auto n = smoothSection(*c, points, dev);
            if (!n || dev > within) break;
            dev1 = std::max(dev1, dev);
            rebuilt.push_back(std::move(n));
        }
    }
    if (rebuilt.size() != sections.size()) return false;
    std::vector<const ON_Curve*> raw;
    for (const auto& c : rebuilt) raw.push_back(c.get());
    // Seams and directions lined up as usual (whether or not their knots then match: moving the seams adds knots in
    // different places), then each rebuilt once more from its lined-up seam, so all share one knot vector.
    std::vector<ON_NurbsCurve> aligned;
    std::string why;
    if (!matchSections(raw, aligned, why, seams) && aligned.size() != sections.size()) return false;
    // Card 37E: a section whose seam moved far (rotated ellipses, a twisting tower) can need more points the second
    // time: doubled (all alike, so they keep one knot vector) until every one is within, as far as `most` allows.
    std::vector<std::unique_ptr<ON_Curve>> second;
    double dev2 = 0;
    int again = points;
    for (; again <= std::min(most, 512) && second.size() != aligned.size(); again *= 2) {
        second.clear();
        dev2 = 0;
        for (const ON_NurbsCurve& c : aligned) {
            double dev = 0;
            auto n = smoothSection(c, again, dev);
            if (!n || dev > within) break;
            dev2 = std::max(dev2, dev);
            second.push_back(std::move(n));
        }
        if (second.size() == aligned.size()) break;
    }
    if (second.size() != aligned.size()) return false;
    raw.clear();
    for (const auto& c : second) raw.push_back(c.get());
    SeamControl natural;
    natural.natural = true;
    if (!matchSections(raw, out, why, &natural)) return false;
    if (pointsOut) *pointsOut = again;
    if (deviationOut) *deviationOut = dev1 + dev2;
    return true;
}

// Card 59E-1: a curve's joins: interior knots of full multiplicity (its degree or more), where its pieces meet (a chain
// of lines and arcs, FilletCorners' rounded rectangle). The curve's pieces do not share control points across them.
std::vector<double> joinsOf(const ON_NurbsCurve& c)
{
    std::vector<double> out;
    const int n = c.KnotCount(), p = c.Degree();
    const double lo = c.m_knot[p - 1], hi = c.m_knot[n - p];
    for (int i = 0; i < n;) {
        int j = i;
        while (j < n && std::abs(c.m_knot[j] - c.m_knot[i]) <= 1e-12 * (1 + std::abs(c.m_knot[i]))) ++j;
        if (j - i >= p && c.m_knot[i] > lo + 1e-12 && c.m_knot[i] < hi - 1e-12) out.push_back(c.m_knot[i]);
        i = j;
    }
    return out;
}

// Card 59E-1: sections that are chains of as many pieces each (rounded rectangles drawn alike) matched join to join,
// exactly: each closed one's seam moved to the join nearest where the previous section starts, turned to run the same
// way, then its knots spread so piece k of every section spans the same stretch of the parameter (a piece's own shape
// does not change: no control points are shared across a full-multiplicity join). Then matched as usual (natural seams).
// False when they are not such chains.
bool joinsMatched(const std::vector<const ON_Curve*>& sections, std::vector<ON_NurbsCurve>& out)
{
    const size_t K = sections.size();
    std::vector<ON_NurbsCurve> cs(K);
    size_t joins = 0;
    for (size_t k = 0; k < K; ++k) {
        if (!sections[k] || !sections[k]->GetNurbForm(cs[k])) return false;
        if (cs[k].IsPeriodic()) cs[k].ClampEnd(2);
        cs[k].SetDomain(0.0, 1.0);
        const size_t j = joinsOf(cs[k]).size();
        if (j == 0 || (k > 0 && j != joins) || cs[k].IsClosed() != cs[0].IsClosed()) return false;
        joins = j;
    }
    const bool loops = cs[0].IsClosed();
    for (size_t k = 1; k < K; ++k) {
        const ON_NurbsCurve& prev = cs[k - 1];
        const ON_3dPoint pm = middleOf(prev), cm = middleOf(cs[k]);
        std::vector<ON_NurbsCurve> tries;
        for (int dir = 0; dir < 2; ++dir) {
            ON_NurbsCurve c = cs[k];
            if (dir) {
                c.Reverse();
                c.SetDomain(0.0, 1.0);
            }
            if (loops) {
                // The seam to the join (or the start) nearest where the previous section starts, seen from the middles.
                const ON_3dPoint target = cm + (prev.PointAtStart() - pm);
                double best = c.Domain().Min(), gap = c.PointAtStart().DistanceTo(target);
                for (double t : joinsOf(c))
                    if (c.PointAt(t).DistanceTo(target) < gap) gap = c.PointAt(t).DistanceTo(target), best = t;
                if (best > c.Domain().Min()) c.ChangeClosedCurveSeam(best);
                c.SetDomain(0.0, 1.0);
            }
            if (joinsOf(c).size() != joins) return false;
            tries.push_back(std::move(c));
        }
        cs[k] = sampleDistance(tries[0], cm, prev, pm) <= sampleDistance(tries[1], cm, prev, pm) ? tries[0] : tries[1];
    }
    // Piece i of every section from i / n to (i + 1) / n.
    const double pieces = double(joins + 1);
    for (ON_NurbsCurve& c : cs) {
        std::vector<double> at = {c.Domain().Min()};
        for (double t : joinsOf(c)) at.push_back(t);
        at.push_back(c.Domain().Max());
        for (int i = 0; i < c.KnotCount(); ++i) {
            const double v = c.m_knot[i];
            size_t seg = 0;
            while (seg + 2 < at.size() && v >= at[seg + 1] - 1e-12 * (1 + std::abs(v))) ++seg;
            const double a = at[seg], b = at[seg + 1];
            const double f = b > a ? std::clamp((v - a) / (b - a), 0.0, 1.0) : 0.0;
            c.m_knot[i] = (double(seg) + f) / pieces;
        }
        if (!c.IsValid()) return false;
    }
    std::vector<const ON_Curve*> raw;
    for (const ON_NurbsCurve& c : cs) raw.push_back(&c);
    SeamControl natural;
    natural.natural = true;
    std::string why;
    return matchSections(raw, out, why, &natural);
}

double innerSectionsMiss(const ON_Brep& loft, const std::vector<const ON_Curve*>& sections)
{
    double worst = 0;
    for (size_t k = 1; k + 1 < sections.size(); ++k) {
        const ON_Curve* c = sections[k];
        if (!c) continue;
        const ON_Interval d = c->Domain();
        for (int i = 0; i < 48; ++i) {
            const ON_3dPoint p = c->PointAt(d.ParameterAt((i + 0.5) / 48.0));
            double best = ON_DBL_MAX;
            for (int f = 0; f < loft.m_F.Count(); ++f) {
                const ON_Surface* srf = loft.m_F[f].SurfaceOf();
                if (!srf) continue;
                double u = 0, v = 0;
                best = std::min(best, nearestOnSurface(*srf, p, u, v));
            }
            if (best < ON_DBL_MAX) worst = std::max(worst, best);
        }
    }
    return worst;
}

double oneStructureDeviation(const std::vector<const ON_Curve*>& sections, double tol)
{
    double longest = 0;
    for (const ON_Curve* c : sections)
        if (c) longest = std::max(longest, arcLength(*c, c->Domain().Min(), c->Domain().Max()));
    return std::max(std::max(tol, 1e-9), kOneStructureShare * longest);
}

OneStructure oneStructure(const std::vector<const ON_Curve*>& sections, double maxDeviation, const SeamControl* seams)
{
    OneStructure out;
    if (sections.size() < 2) return out;
    for (const ON_Curve* c : sections)
        if (!c) return out;
    if (sectionsHaveCorners(sections)) {
        out.kept = "they have corners (the surface keeps them, as creases)";
        return out;
    }
    // As drawn: matched (seams lined up, knots merged) and lofted once. Kept when that loft is one face without a
    // crease and either no section gained control points (circles, copies of one curve) or a rebuild would not be
    // lighter. Chains of arcs and lines can share one structure and still crease between the sections: rebuilt.
    std::vector<ON_NurbsCurve> matched;
    std::string why;
    bool smoothAsDrawn = false, same = false;
    int asDrawn = 0;
    if (matchSections(sections, matched, why, seams)) {
        same = true;
        for (size_t k = 0; k < sections.size() && same; ++k) {
            ON_NurbsCurve own;
            same = sections[k]->GetNurbForm(own) && own.CVCount() == matched[k].CVCount() && own.Degree() == matched[k].Degree() &&
                   own.IsRational() == matched[k].IsRational();
        }
        const LoftResult t = loftMatched(matched, LoftStyle::Normal, false);
        smoothAsDrawn = t.brep && t.brep->m_F.Count() == 1 && creasesOf(t.brep->m_F[0], false, ON_PI / 180.0, nullptr).empty();
        asDrawn = matched.empty() ? 0 : matched[0].CVCount();
    }
    if (smoothAsDrawn && same) {
        out.kept = "they already share one structure";
        return out;
    }
    // Chains of as many pieces each, matched join to join: exact (no deviation), and kept when their loft is one face
    // without a crease. Not when the user moved a seam (they are re-seamed at joins here).
    bool userSeams = false;
    if (seams)
        for (size_t k = 0; k < seams->seams.size(); ++k) userSeams = userSeams || seams->seams[k].IsValid() || (k < seams->flip.size() && seams->flip[k]);
    std::vector<ON_NurbsCurve> chained;
    if (!userSeams && joinsMatched(sections, chained)) {
        const LoftResult t = loftMatched(chained, LoftStyle::Normal, false);
        if (t.brep && t.brep->m_F.Count() == 1 && creasesOf(t.brep->m_F[0], false, ON_PI / 180.0, nullptr).empty() &&
            (!smoothAsDrawn || chained[0].CVCount() < asDrawn)) {
            out.points = chained[0].CVCount();
            out.deviation = 0;
            out.joinToJoin = true;
            for (const ON_NurbsCurve& c : chained) out.curves.push_back(std::make_unique<ON_NurbsCurve>(c));
            return out;
        }
    }
    std::vector<ON_NurbsCurve> smooth;
    if (!smoothMatched(sections, seams, 0.5 * maxDeviation, 512, smooth, &out.points, &out.deviation)) {
        out.kept = "they could not be rebuilt within that";
        out.points = 0;
        return out;
    }
    if (smoothAsDrawn && !smooth.empty() && smooth[0].CVCount() >= asDrawn) {
        out.kept = "as drawn they loft as one face and are no heavier";
        out.points = 0;
        out.deviation = 0;
        return out;
    }
    for (const ON_NurbsCurve& c : smooth) out.curves.push_back(std::make_unique<ON_NurbsCurve>(c));
    return out;
}

LoftResult loftCurves(const std::vector<const ON_Curve*>& sections, LoftStyle style, bool closed, double tol, const SeamControl* seams,
                      const LoftEnds* ends)
{
    LoftResult out;
    const bool startPt = ends && ends->start.IsValid(), endPt = ends && ends->end.IsValid();
    if (sections.size() + (startPt ? 1 : 0) + (endPt ? 1 : 0) < 2 || sections.empty()) {
        out.error = "Select at least two curves (or a curve and a point).";
        return out;
    }
    if (closed && (startPt || endPt)) {
        out.error = "A loft to a point cannot be closed.";
        return out;
    }
    // A point as the first or last section: a copy of its neighbour collapsed onto it (each control point keeps its weight).
    auto collapsed = [](const ON_NurbsCurve& like, const ON_3dPoint& p) {
        ON_NurbsCurve c = like;
        for (int i = 0; i < c.CVCount(); ++i) {
            const double w = c.IsRational() ? c.Weight(i) : 1.0;
            if (c.IsRational()) c.SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
            else c.SetCV(i, p);
        }
        return c;
    };
    auto withEnds = [&](std::vector<ON_NurbsCurve>& m) {
        if (startPt) m.insert(m.begin(), collapsed(m.front(), ends->start));
        if (endPt) m.push_back(collapsed(m.back(), ends->end));
    };
    auto kinks = [](const LoftResult& r) {
        return r.brep && r.brep->m_F.Count() == 1 && !creasesOf(r.brep->m_F[0], false, ON_PI / 180.0, nullptr).empty();
    };
    // N-G2: smooth sections rebuilt as smooth cubic curves within the tolerance, all with as many control points (so one
    // knot vector), then lofted. For sections that will not match up as they are (sphere sections from an intersection:
    // smooth chains of 30 to 60 cubic pieces, each section's breaks elsewhere; wd04), and for smooth sections whose loft
    // still bends sharply (ellipses, made of arcs whose weights no longer line up once their seams are matched: Loft then
    // split the surface "at the sections' corners" though they have none). Null when they have corners or cannot be.
    // `most`: at most this many control points round (512 at most).
    double within = 0.5 * std::max(tol, 1e-9);  // how near a rebuilt section must stay (half each time: rebuilt twice)
    auto smoothLoft = [&](int most) -> std::optional<LoftResult> {
        std::vector<ON_NurbsCurve> smooth;
        if (!smoothMatched(sections, seams, within, most, smooth, nullptr, nullptr)) return std::nullopt;
        withEnds(smooth);
        LoftResult again = loftMatched(smooth, style, closed);
        if (!again.brep || kinks(again)) return std::nullopt;
        return again;
    };
    std::vector<ON_NurbsCurve> cs;
    if (!matchSections(sections, cs, out.error, seams)) {
        if (style != LoftStyle::Developable)
            if (auto r = smoothLoft(512)) return std::move(*r);
        return out;
    }
    withEnds(cs);
    if (style != LoftStyle::Developable) {
        // Matched by merging every section's knots: smooth sections each with their own breaks (sphere sections) come out
        // far heavier than any one of them (769 control points round from sections of 97 to 181). Rebuilt they are light.
        int own = 0;
        for (const ON_Curve* c : sections) {
            ON_NurbsCurve n;
            if (c->GetNurbForm(n)) own = std::max(own, n.CVCount());
        }
        if (!cs.empty() && cs[0].CVCount() > 64 && cs[0].CVCount() > 2 * own)
            if (auto light = smoothLoft(cs[0].CVCount() / 2)) return std::move(*light);  // only if it is lighter
        LoftResult r = loftMatched(cs, style, closed);
        if (kinks(r)) {
            if (auto again = smoothLoft(512)) return std::move(*again);
            // Batch 34B (gap 4): chained sections (lines and G2 blends joined) whose joins sit at slightly different
            // fractions of their length fold the surface at every join, in slivers a hundred-thousandth wide that cannot
            // be capped (and are slow to draw). Not within the tolerance at 512 points, they are refitted within a
            // looser deviation: two millionths of the longest section (0.18 on a 90000 long plan), said in the result.
            double longest = 0;
            for (const ON_Curve* c : sections) longest = std::max(longest, arcLength(*c, c->Domain().Min(), c->Domain().Max()));
            const double loose = std::max(within, 2e-6 * longest);
            if (loose > within && !sectionsHaveCorners(sections)) {
                within = loose;
                if (auto again = smoothLoft(512)) {
                    again->refitDeviation = loose;
                    return std::move(*again);
                }
            }
        }
        return r;
    }

    // Developable: one ruled face between each two neighbours, joined.
    if (closed) {
        out.error = "A developable loft cannot be closed.";
        return out;
    }
    std::vector<std::unique_ptr<ON_Brep>> faces;
    for (size_t k = 0; k + 1 < cs.size(); ++k) {
        std::string why;
        std::unique_ptr<ON_NurbsSurface> s = developableBetween(cs[k], cs[k + 1], tol, why);
        if (!s) {
            out.error = why;
            return out;
        }
        auto b = std::make_unique<ON_Brep>();
        ON_Surface* raw = s.release();
        if (!b->Create(raw)) {
            delete raw;
            out.error = "The developable surface could not be made.";
            return out;
        }
        faces.push_back(std::move(b));
        out.params.push_back(double(k));
    }
    out.params.push_back(double(cs.size() - 1));
    if (faces.size() == 1) {
        out.brep = std::move(faces[0]);
        return out;
    }
    std::vector<const ON_Brep*> parts;
    for (const auto& f : faces) parts.push_back(f.get());
    JoinBrepsResult j = joinBreps(parts, std::max(tol, 1e-6));
    if (j.breps.size() == 1 && j.used[0].size() == faces.size()) {
        out.brep = std::move(j.breps[0]);
        return out;
    }
    auto all = std::make_unique<ON_Brep>();
    for (const auto& f : faces) all->Append(*f);
    out.brep = std::move(all);
    return out;
}

}  // namespace dn
