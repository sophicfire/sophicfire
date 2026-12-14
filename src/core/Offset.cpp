// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Offset.h"

#include <algorithm>
#include <cmath>

#include "core/ArcMath.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"

namespace dn {

namespace {

using CurvePtr = std::unique_ptr<ON_Curve>;

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// Square to the curve, to its left seen from the plane's normal Z.
ON_3dVector leftOf(const ON_3dVector& Z, const ON_3dVector& T) { return unit(ON_CrossProduct(Z, T)); }

// The curve as pieces offset one by one: lines, arcs, and free-form stretches between kinks.
std::vector<CurvePtr> piecesOf(const ON_Curve& c, double tol)
{
    std::vector<CurvePtr> out;
    for (auto& seg : explodeCurve(c, tol)) {
        if (ON_LineCurve::Cast(seg.get()) || ON_ArcCurve::Cast(seg.get())) {
            out.push_back(std::move(seg));
            continue;
        }
        if (seg->IsLinear(tol)) {
            out.push_back(std::make_unique<ON_LineCurve>(seg->PointAtStart(), seg->PointAtEnd()));
            continue;
        }
        ON_Arc arc;
        if (seg->IsArc(nullptr, &arc, tol)) {
            auto a = std::make_unique<ON_ArcCurve>(arc);
            if (a->PointAtStart().DistanceTo(seg->PointAtStart()) <= tol && a->PointAtEnd().DistanceTo(seg->PointAtEnd()) <= tol) {
                out.push_back(std::move(a));
                continue;
            }
        }
        // Free-form: split where it turns sharply (each part is offset smoothly on its own).
        CurvePtr rest = std::move(seg);
        for (int guard = 0; guard < 1000; ++guard) {
            const ON_Interval d = rest->Domain();
            double t = 0;
            if (!rest->GetNextDiscontinuity(ON::continuity::G1_continuous, d.Min(), d.Max(), &t)) break;
            if (t <= d.Min() + 1e-9 * d.Length() || t >= d.Max() - 1e-9 * d.Length()) break;
            ON_Curve *l = nullptr, *r = nullptr;
            if (!rest->Split(t, l, r)) {
                delete l;
                delete r;
                break;
            }
            out.push_back(CurvePtr(l));
            rest.reset(r);
        }
        out.push_back(std::move(rest));
    }
    return out;
}

// ---- one piece

// ---- fitting a smooth curve to the exact offset

// Cubic B-spline basis values at u for knots `U` (full vector, four copies at each end): the four
// non-zero ones and the first control point they belong to.
int basis(const std::vector<double>& U, double u, double N[4])
{
    const int n = int(U.size()) - 5;  // last control point index
    int k = 3;                        // span: U[k] <= u < U[k+1]
    if (u >= U[size_t(n + 1)]) k = n;
    else
        k = int(std::upper_bound(U.begin() + 3, U.begin() + n + 2, u) - U.begin()) - 1;
    k = std::clamp(k, 3, n);
    double left[4], right[4];
    N[0] = 1;
    for (int j = 1; j <= 3; ++j) {
        left[j] = u - U[size_t(k + 1 - j)];
        right[j] = U[size_t(k + j)] - u;
        double saved = 0;
        for (int r = 0; r < j; ++r) {
            const double den = right[r + 1] + left[j - r];
            const double tmp = den != 0 ? N[r] / den : 0;
            N[r] = saved + right[r + 1] * tmp;
            saved = left[j - r] * tmp;
        }
        N[j] = saved;
    }
    return k - 3;
}

// A free-form piece offset: one smooth cubic curve (single knots, so about one control point per span)
// fitted by least squares to points of the exact offset, its ends exactly on the offset's ends. Knots
// are added where it strays more than half the tolerance, with more points there, until it does not.
CurvePtr fitOffset(const ON_Curve& c, const ON_3dVector& Z, double dist, double tol, bool even = false)
{
    const ON_Interval dom = c.Domain();
    auto at = [&](double t) { return c.PointAt(t) + dist * leftOf(Z, c.TangentAt(t)); };
    // Where to start: knots where the curve turns by 30 degrees, and at any sharp turn inside it.
    std::vector<double> ts{dom.Min()};
    {
        const int n = std::max(16, 8 * c.SpanCount());
        ON_3dVector from = unit(c.TangentAt(dom.Min()));
        for (int i = 1; i < n; ++i) {
            const double t = dom.ParameterAt(double(i) / n);
            const ON_3dVector tt = unit(c.TangentAt(t));
            if (tt * from < std::cos(ON_PI / 6)) {
                ts.push_back(t);
                from = tt;
            }
        }
        ts.push_back(dom.Max());
    }
    // The points fitted: 12 per starting stretch, each with its parameter on the original and, for the
    // fit, a position along the offset (chord length).
    struct Sample {
        double t;
        ON_3dPoint p;
        double u = 0;
    };
    std::vector<Sample> pts;
    for (size_t i = 0; i + 1 < ts.size(); ++i)
        for (int k = 0; k < 12; ++k) {
            const double t = ts[i] + (ts[i + 1] - ts[i]) * k / 12.0;
            pts.push_back({t, at(t)});
        }
    pts.push_back({dom.Max(), at(dom.Max())});
    auto chordParams = [&]() {
        pts[0].u = 0;
        for (size_t i = 1; i < pts.size(); ++i) pts[i].u = pts[i - 1].u + std::max(pts[i].p.DistanceTo(pts[i - 1].p), 1e-12);
    };
    chordParams();
    const double L = pts.back().u;
    if (!(L > tol)) return std::make_unique<ON_LineCurve>(pts.front().p, pts.back().p);
    // Starting knots: at the stretches' ends (in u).
    std::vector<double> inner;
    for (size_t i = 1; i + 1 < ts.size(); ++i) inner.push_back(pts[12 * i].u);
    // One least-squares fit for the given inner knots; the samples' positions on it are improved.
    auto solve = [&](const std::vector<double>& inner, double& worst, std::vector<double>& errAt) -> std::unique_ptr<ON_NurbsCurve> {
        // Full knot vector and least squares for the inner control points (the ends are fixed).
        std::vector<double> U{0, 0, 0, 0};
        U.insert(U.end(), inner.begin(), inner.end());
        U.insert(U.end(), {L, L, L, L});
        const int ncv = int(inner.size()) + 4, m = ncv - 2;
        std::vector<double> A(size_t(m * m), 0.0);
        std::vector<ON_3dVector> b(static_cast<size_t>(m), ON_3dVector::ZeroVector);
        const ON_3dPoint P0 = pts.front().p, Pn = pts.back().p;
        for (const Sample& sm : pts) {
            double N[4];
            const int first = basis(U, std::clamp(sm.u, 0.0, L), N);
            ON_3dVector r = ON_3dVector(sm.p);
            for (int a = 0; a < 4; ++a) {
                const int ia = first + a;
                if (ia == 0) r -= N[a] * ON_3dVector(P0);
                if (ia == ncv - 1) r -= N[a] * ON_3dVector(Pn);
            }
            for (int a = 0; a < 4; ++a) {
                const int ia = first + a - 1;
                if (ia < 0 || ia >= m) continue;
                b[size_t(ia)] += N[a] * r;
                for (int e = 0; e < 4; ++e) {
                    const int ie = first + e - 1;
                    if (ie >= 0 && ie < m) A[size_t(ia * m + ie)] += N[a] * N[e];
                }
            }
        }
        // Solve (banded, symmetric): Gaussian elimination without pivoting, a little damping for spans
        // that hold few points.
        for (int i = 0; i < m; ++i) A[size_t(i * m + i)] += 1e-12;
        for (int i = 0; i < m; ++i) {
            const double piv = A[size_t(i * m + i)];
            if (std::abs(piv) < 1e-300) return nullptr;
            for (int r = i + 1; r < std::min(m, i + 4); ++r) {
                const double f = A[size_t(r * m + i)] / piv;
                if (f == 0) continue;
                for (int col = i; col < std::min(m, i + 4); ++col) A[size_t(r * m + col)] -= f * A[size_t(i * m + col)];
                b[size_t(r)] -= f * b[size_t(i)];
            }
        }
        std::vector<ON_3dVector> x(static_cast<size_t>(m), ON_3dVector::ZeroVector);
        for (int i = m - 1; i >= 0; --i) {
            ON_3dVector v = b[size_t(i)];
            for (int col = i + 1; col < std::min(m, i + 4); ++col) v -= A[size_t(i * m + col)] * x[size_t(col)];
            x[size_t(i)] = v / A[size_t(i * m + i)];
        }
        auto nc = std::make_unique<ON_NurbsCurve>(3, false, 4, ncv);
        nc->SetCV(0, P0);
        for (int i = 0; i < m; ++i) nc->SetCV(i + 1, ON_3dPoint(x[size_t(i)]));
        nc->SetCV(ncv - 1, Pn);
        for (size_t k = 1; k + 1 < U.size(); ++k) nc->m_knot[k - 1] = U[k];
        // How far each point is from the fit: moved to its nearest place on it (a few Newton steps from
        // where it was), which also improves its position for the next round.
        worst = 0;
        errAt.assign(pts.size(), 0.0);
        for (size_t i = 0; i < pts.size(); ++i) {
            double u = pts[i].u;
            if (i > 0 && i + 1 < pts.size())
                for (int it = 0; it < 4; ++it) {
                    ON_3dPoint q;
                    ON_3dVector d1, d2;
                    nc->Ev2Der(u, q, d1, d2);
                    const ON_3dVector r = q - pts[i].p;
                    const double den = d1 * d1 + r * d2;
                    if (std::abs(den) < 1e-300) break;
                    u = std::clamp(u - (r * d1) / den, 0.0, L);
                }
            pts[i].u = u;
            errAt[i] = nc->PointAt(u).DistanceTo(pts[i].p);
            worst = std::max(worst, errAt[i]);
        }
        return nc;
    };
    std::unique_ptr<ON_NurbsCurve> best;
    for (int round = 0; round < 120; ++round) {
        double worst = 0;
        std::vector<double> errAt;
        auto nc = solve(inner, worst, errAt);
        if (!nc) return nullptr;
        best = std::move(nc);
        if (worst <= 0.5 * tol) break;
        // Add a knot in the middle of the spans that stray most (the worst third of those too far off:
        // a knot changes its neighbours too, so the others may come right without one), and points there.
        std::vector<double> U{0, 0, 0, 0};
        U.insert(U.end(), inner.begin(), inner.end());
        U.insert(U.end(), {L, L, L, L});
        std::vector<std::pair<double, double>> spanErr;  // worst error, span middle
        for (size_t i = 0; i < pts.size(); ++i) {
            if (errAt[i] <= 0.5 * tol) continue;
            const auto hi = std::upper_bound(U.begin() + 3, U.end() - 3, pts[i].u);
            const double a = *(hi - 1), z = *hi;
            if (z - a < 0.1 * tol) continue;  // spans shorter than the tolerance are not split
            const double mid = 0.5 * (a + z);
            auto it = std::find_if(spanErr.begin(), spanErr.end(), [&](const auto& e) { return e.second == mid; });
            if (it == spanErr.end()) spanErr.push_back({errAt[i], mid});
            else it->first = std::max(it->first, errAt[i]);
        }
        std::sort(spanErr.begin(), spanErr.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        std::vector<double> add;
        for (size_t k = 0; k < std::max<size_t>(1, (spanErr.size() + 2) / 3) && k < spanErr.size(); ++k) add.push_back(spanErr[k].second);
        if (add.empty()) break;
        inner.insert(inner.end(), add.begin(), add.end());
        std::sort(inner.begin(), inner.end());
        std::vector<Sample> denser;
        for (size_t i = 0; i < pts.size(); ++i) {
            denser.push_back(pts[i]);
            if (i + 1 == pts.size()) break;
            bool near = false;
            for (double k : add) near = near || (std::abs(pts[i].u - k) < 2 * (pts[i + 1].u - pts[i].u) + 1e-12 || std::abs(pts[i + 1].u - k) < 2 * (pts[i + 1].u - pts[i].u) + 1e-12 || (pts[i].u <= k && k <= pts[i + 1].u));
            if (near) {
                const double t = 0.5 * (pts[i].t + pts[i + 1].t);
                denser.push_back({t, at(t), 0.5 * (pts[i].u + pts[i + 1].u)});
            }
        }
        pts = std::move(denser);
    }
    // Evener knots (`even`): the knots added where the fit strayed bunch up, and each one shows as a
    // structure line. The same number of knots is tried spread evenly along the curve, then the found
    // ones smoothed (each moved towards the middle of its neighbours, less and less); the first that is
    // within the tolerance too is kept. At least eight points a span are fitted.
    const size_t added = best ? size_t(best->CVCount() - 4) : 0;
    if (even && added > 0) {
        while (pts.size() < 8 * (added + 2) + 1) {
            std::vector<Sample> denser;
            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                denser.push_back(pts[i]);
                const double t = 0.5 * (pts[i].t + pts[i + 1].t);
                denser.push_back({t, at(t), 0.5 * (pts[i].u + pts[i + 1].u)});
            }
            denser.push_back(pts.back());
            pts = std::move(denser);
        }
        const std::vector<Sample> kept = pts;
        // From evenly spread to the found knots smoothed a little: the first that fits.
        std::vector<std::vector<double>> tries;
        {
            std::vector<double> evenly(added);
            for (size_t i = 0; i < added; ++i) evenly[i] = L * double(i + 1) / double(added + 1);
            tries.push_back(evenly);
        }
        for (int passes : {200, 50, 12, 3}) {
            std::vector<double> k = inner;
            for (int p = 0; p < passes; ++p) {
                std::vector<double> nk = k;
                for (size_t i = 0; i < k.size(); ++i)
                    nk[i] = (k[i] + (i ? k[i - 1] : 0.0) + (i + 1 < k.size() ? k[i + 1] : L)) / 3;
                k = std::move(nk);
            }
            tries.push_back(std::move(k));
        }
        for (const auto& knots : tries) {
            pts = kept;
            for (int round = 0; round < 6; ++round) {
                double worst = 0;
                std::vector<double> errAt;
                auto nc = solve(knots, worst, errAt);
                if (!nc) break;
                if (worst <= 0.5 * tol) {
                    best = std::move(nc);
                    return best;
                }
            }
        }
    }
    return best;
}

// A free-form piece offset, leaving out where the offset runs backwards: where the curve bends tighter
// than the distance (towards the side offset to), the offset point moves against the curve and forms
// a swallowtail, which always lies too near the curve and is dropped anyway; fitting it would only
// make a tangle of tiny pieces beside its cusps. The forward stretches are fitted; where they cross,
// the clean-up joins them.
std::vector<CurvePtr> fitForward(const ON_Curve& c, const ON_3dVector& Z, double dist, double tol, bool even)
{
    std::vector<CurvePtr> out;
    const ON_Interval dom = c.Domain();
    auto forward = [&](double t) {  // 1 - distance x curvature towards the offset side: > 0 runs forward
        return 1 - dist * (c.CurvatureAt(t) * leftOf(Z, c.TangentAt(t)));
    };
    const int n = std::max(64, 16 * c.SpanCount());
    std::vector<std::pair<double, double>> runs;
    double start = forward(dom.Min()) > 0 ? dom.Min() : ON_UNSET_VALUE;
    double prevT = dom.Min();
    bool prevOk = forward(dom.Min()) > 0;
    for (int i = 1; i <= n; ++i) {
        const double t = dom.ParameterAt(double(i) / n);
        const bool ok = forward(t) > 0;
        if (ok != prevOk) {
            double lo = prevT, hi = t;  // where it changes
            for (int k = 0; k < 40; ++k) {
                const double m = 0.5 * (lo + hi);
                ((forward(m) > 0) == prevOk ? lo : hi) = m;
            }
            const double x = 0.5 * (lo + hi);
            if (ok) start = x;
            else runs.push_back({start, x});
        }
        prevT = t;
        prevOk = ok;
    }
    if (prevOk) runs.push_back({start, dom.Max()});
    for (const auto& [a, b] : runs) {
        if (b - a <= 1e-9 * dom.Length()) continue;
        if (a == dom.Min() && b == dom.Max()) {
            if (CurvePtr f = fitOffset(c, Z, dist, tol, even)) out.push_back(std::move(f));
            continue;
        }
        CurvePtr part(c.DuplicateCurve());
        if (!part->Trim(ON_Interval(a, b))) continue;
        if (CurvePtr f = fitOffset(*part, Z, dist, tol, even)) out.push_back(std::move(f));
    }
    return out;
}

// One piece offset: usually one curve; none when it vanishes (an arc offset towards its centre by its
// radius or more), several when a free-form piece runs backwards in places (see fitForward).
std::vector<CurvePtr> offsetPiece(const ON_Curve& c, const ON_3dVector& Z, double dist, double tol, const OffsetFit& fit)
{
    std::vector<CurvePtr> out;
    if (const auto* l = ON_LineCurve::Cast(&c)) {
        const ON_3dVector n = leftOf(Z, l->m_line.Direction());
        auto ln = std::make_unique<ON_LineCurve>(l->m_line.from + dist * n, l->m_line.to + dist * n);
        ln->SetDomain(l->Domain()[0], l->Domain()[1]);
        out.push_back(std::move(ln));
        return out;
    }
    if (const auto* a = ON_ArcCurve::Cast(&c)) {
        ON_Arc arc = a->m_arc;
        // Counterclockwise seen from Z: the left is towards the centre.
        const double r = arc.Radius() - (arc.plane.zaxis * Z > 0 ? dist : -dist);
        if (r <= tol) return out;
        arc.radius = r;
        out.push_back(std::make_unique<ON_ArcCurve>(arc, a->Domain()[0], a->Domain()[1]));
        return out;
    }
    return fitForward(c, Z, dist, fit.tol, fit.evenKnots);
}

// ---- corners

bool trimEnd(CurvePtr& c, double t)
{
    const ON_Interval d = c->Domain();
    if (t <= d.Min() + 1e-12 * d.Length()) return false;
    if (t >= d.Max() - 1e-12 * d.Length()) return true;
    return c->Trim(ON_Interval(d.Min(), t));
}
bool trimStart(CurvePtr& c, double t)
{
    const ON_Interval d = c->Domain();
    if (t >= d.Max() - 1e-12 * d.Length()) return false;
    if (t <= d.Min() + 1e-12 * d.Length()) return true;
    return c->Trim(ON_Interval(t, d.Max()));
}

// Between the offsets of two neighbouring pieces: trim both where they cross (inside of a corner), or
// fill the gap (outside of it). `turn` is how the original curve turns there (positive: left).
std::vector<CurvePtr> joinCorner(CurvePtr& a, CurvePtr& b, double turn, double dist, const ON_3dVector& Z,
                                 OffsetCorner corner, double tol)
{
    std::vector<CurvePtr> fill;
    const ON_3dPoint e = a->PointAtEnd(), s = b->PointAtStart();
    if (e.DistanceTo(s) <= tol) return fill;
    if (turn * dist > 0) {
        // The offsets overlap: cut both where they meet, nearest the corner.
        const ON_3dPoint mid = 0.5 * (e + s);
        double best = 1e300;
        CurveHit hit{};
        for (const CurveHit& h : intersectCurves(*a, *b, tol))
            if (h.point.DistanceTo(mid) < best) best = h.point.DistanceTo(mid), hit = h;
        if (best < 1e300 && trimEnd(a, hit.ta) && trimStart(b, hit.tb)) return fill;
        fill.push_back(std::make_unique<ON_LineCurve>(e, s));  // left for the clean-up to remove
        return fill;
    }
    const ON_3dVector ta = unit(a->TangentAt(a->Domain().Max())), tb = unit(b->TangentAt(b->Domain().Min()));
    if (corner == OffsetCorner::Sharp) {
        // The two directions carried on until they meet.
        const ON_3dVector w = s - e;
        const double den = (ON_CrossProduct(ta, tb) * Z);
        if (std::abs(den) > 1e-9) {
            const double u = ON_CrossProduct(w, tb) * Z / den, v = -(ON_CrossProduct(w, ta) * Z) / den;
            if (u > 0 && v > 0) {
                const ON_3dPoint x = e + u * ta;
                if (u > tol) fill.push_back(std::make_unique<ON_LineCurve>(e, x));
                if (x.DistanceTo(s) > tol) fill.push_back(std::make_unique<ON_LineCurve>(x, s));
                return fill;
            }
        }
    }
    if (auto arc = arcStartDirEnd(e, ta, s, tol)) fill.push_back(std::make_unique<ON_ArcCurve>(*arc));
    else fill.push_back(std::make_unique<ON_LineCurve>(e, s));
    return fill;
}

// ---- clean-up

// Distance from points to the original curve, piece by piece (lines and arcs exactly; a nearest point
// may lie just past a corner, where a search over the whole curve can settle on the corner itself).
// Free-form pieces are first measured on a fine polyline of them; only when that answer is near the
// threshold asked about is the exact search used.
struct Nearness {
    std::vector<CurvePtr> pieces;
    std::vector<ON_Polyline> lines;  // per free-form piece (empty for lines and arcs)
    std::vector<double> sag;         // how far each polyline may stray from its piece

    explicit Nearness(std::vector<CurvePtr> ps) : pieces(std::move(ps))
    {
        for (const auto& c : pieces) {
            ON_Polyline pl;
            double worst = 0;
            if (!ON_LineCurve::Cast(c.get()) && !ON_ArcCurve::Cast(c.get())) {
                const int n = 32 * std::max(1, c->SpanCount());
                for (int i = 0; i <= n; ++i) pl.Append(c->PointAt(c->Domain().ParameterAt(double(i) / n)));
                for (int i = 0; i < n; ++i) {
                    const ON_3dPoint m = c->PointAt(c->Domain().ParameterAt((i + 0.5) / n));
                    worst = std::max(worst, m.DistanceTo(0.5 * (pl[i] + pl[i + 1])));
                }
            }
            lines.push_back(pl);
            sag.push_back(2 * worst);
        }
    }
    // Whether p lies at least `d` from the curve.
    bool atLeast(const ON_3dPoint& p, double d) const
    {
        for (size_t k = 0; k < pieces.size(); ++k) {
            const ON_Curve* c = pieces[k].get();
            double dist;
            if (const auto* l = ON_LineCurve::Cast(c)) {
                double t = 0;
                l->m_line.ClosestPointTo(p, &t);
                dist = l->m_line.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p);
            } else if (const auto* a = ON_ArcCurve::Cast(c)) {
                dist = a->m_arc.ClosestPointTo(p).DistanceTo(p);
            } else {
                const ON_Polyline& pl = lines[k];
                dist = 1e300;
                for (int i = 0; i + 1 < pl.Count(); ++i) {
                    double t = 0;
                    ON_Line(pl[i], pl[i + 1]).ClosestPointTo(p, &t);
                    dist = std::min(dist, ON_Line(pl[i], pl[i + 1]).PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p));
                }
                if (std::abs(dist - d) <= sag[k] + 1e-12) dist = c->PointAt(closestParameter(*c, p)).DistanceTo(p);
            }
            if (dist < d) return false;
        }
        return true;
    }
};

// A free-form curve cut into pieces that each turn less than 60 degrees: a piece cannot loop over
// itself, so every loop of the curve shows as pieces crossing each other.
std::vector<CurvePtr> spansOf(CurvePtr c)
{
    std::vector<CurvePtr> out;
    const ON_Interval dom = c->Domain();
    const int n = std::max(1, c->SpanCount()) * 16;
    std::vector<double> cuts;
    ON_3dVector from = unit(c->TangentAt(dom.Min()));
    for (int i = 1; i < n; ++i) {
        const double t = dom.ParameterAt(double(i) / n);
        const ON_3dVector tt = unit(c->TangentAt(t));
        if (tt * from < 0.5) {
            cuts.push_back(t);
            from = tt;
        }
    }
    CurvePtr rest = std::move(c);
    for (double t : cuts) {
        ON_Curve *l = nullptr, *r = nullptr;
        if (!rest->Split(t, l, r)) {
            delete l;
            delete r;
            continue;
        }
        out.push_back(CurvePtr(l));
        rest.reset(r);
    }
    out.push_back(std::move(rest));
    return out;
}

// Where two curves in a plane cross: their pieces are taken as short straight runs, and wherever two
// runs cross, those stretches are looked at again in finer runs, until the crossing is pinned down.
// It does not rely on the curves' derivatives, so it is safe beside cusps (sharp turns of an offset
// where the curve barely moves).
struct Crossing {
    double ta, tb;
    ON_3dPoint p;
};
void crossingsIn(const ON_Curve& a, double a0, double a1, const ON_Curve& b, double b0, double b1, const ON_Plane& pl,
                 int depth, double tol, std::vector<Crossing>& out)
{
    const int n = 8;
    auto flat = [&](const ON_Curve& c, double t) {
        const ON_3dVector v = c.PointAt(t) - pl.origin;
        return ON_2dPoint(v * pl.xaxis, v * pl.yaxis);
    };
    ON_2dPoint pa[n + 1], pb[n + 1];
    for (int i = 0; i <= n; ++i) {
        pa[i] = flat(a, a0 + (a1 - a0) * i / n);
        pb[i] = flat(b, b0 + (b1 - b0) * i / n);
    }
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            const ON_2dVector r = pa[i + 1] - pa[i], q = pb[j + 1] - pb[j], w = pb[j] - pa[i];
            const double den = r.x * q.y - r.y * q.x;
            if (std::abs(den) < 1e-300) continue;
            const double u = (w.x * q.y - w.y * q.x) / den, v = (w.x * r.y - w.y * r.x) / den;
            const double slack = depth == 0 ? 0.05 : 0.25;  // runs only approximate the curve: look a little past their ends
            if (u < -slack || u > 1 + slack || v < -slack || v > 1 + slack) continue;
            const double sa0 = a0 + (a1 - a0) * i / n, sa1 = a0 + (a1 - a0) * (i + 1) / n;
            const double sb0 = b0 + (b1 - b0) * j / n, sb1 = b0 + (b1 - b0) * (j + 1) / n;
            if (depth < 12 && a.PointAt(sa0).DistanceTo(a.PointAt(sa1)) + b.PointAt(sb0).DistanceTo(b.PointAt(sb1)) > 0.01 * tol) {
                crossingsIn(a, sa0, sa1, b, sb0, sb1, pl, depth + 1, tol, out);
                continue;
            }
            // A crossing at the very end of a run (where two pieces of the offset join) counts.
            if (u < -0.01 || u > 1.01 || v < -0.01 || v > 1.01) continue;
            const double ta = sa0 + std::clamp(u, 0.0, 1.0) * (sa1 - sa0), tb = sb0 + std::clamp(v, 0.0, 1.0) * (sb1 - sb0);
            const ON_3dPoint p = a.PointAt(ta);
            if (p.DistanceTo(b.PointAt(tb)) > tol) continue;
            bool known = false;
            for (const Crossing& c : out) known = known || c.p.DistanceTo(p) <= 10 * tol;
            if (!known) out.push_back({ta, tb, p});
        }
}
std::vector<Crossing> crossings(const ON_Curve& a, const ON_Curve& b, const ON_Plane& pl, double tol)
{
    std::vector<Crossing> out;
    // Lines and arcs: exact.
    const bool exact = (ON_LineCurve::Cast(&a) || ON_ArcCurve::Cast(&a)) && (ON_LineCurve::Cast(&b) || ON_ArcCurve::Cast(&b));
    if (exact) {
        for (const CurveHit& h : intersectCurves(a, b, tol)) out.push_back({h.ta, h.tb, h.point});
        return out;
    }
    crossingsIn(a, a.Domain().Min(), a.Domain().Max(), b, b.Domain().Min(), b.Domain().Max(), pl, 0, tol, out);
    return out;
}

// Neighbouring lines along one line become one; neighbouring free-form pieces become one curve again.
std::vector<CurvePtr> mergeLines(std::vector<CurvePtr> segs, double tol)
{
    std::vector<CurvePtr> out;
    for (auto& s : segs) {
        auto* fn = ON_NurbsCurve::Cast(s.get());
        auto* pn = out.empty() ? nullptr : ON_NurbsCurve::Cast(out.back().get());
        // Only where they meet smoothly: a sharp corner (where a loop was cut away) stays a joint.
        if (fn && pn && pn->PointAtEnd().DistanceTo(fn->PointAtStart()) <= 10 * tol &&
            unit(pn->TangentAt(pn->Domain().Max())) * unit(fn->TangentAt(fn->Domain().Min())) > std::cos(ON_PI / 180)) {
            ON_NurbsCurve next(*fn);
            next.SetStartPoint(pn->PointAtEnd());
            if (pn->Append(next)) continue;
        }
        auto* l = ON_LineCurve::Cast(s.get());
        auto* prev = out.empty() ? nullptr : ON_LineCurve::Cast(out.back().get());
        if (l && prev && prev->m_line.to.DistanceTo(l->m_line.from) <= tol &&
            ON_CrossProduct(unit(prev->m_line.Direction()), unit(l->m_line.Direction())).Length() < 1e-9 &&
            prev->m_line.Direction() * l->m_line.Direction() > 0) {
            prev->SetEndPoint(l->m_line.to);
            continue;
        }
        out.push_back(std::move(s));
    }
    return out;
}

// Each free-form stretch of the result refitted on its own (a quarter of the tolerance): near cusps that
// were cut away the first fit is dense, and offsets of offsets would carry that on.
std::vector<CurvePtr> refitSmooth(std::vector<CurvePtr> segs, const ON_3dVector& Z, double tol, bool even)
{
    for (auto& sg : segs) {
        if (!ON_NurbsCurve::Cast(sg.get())) continue;
        if (CurvePtr r = fitOffset(*sg, Z, 0, 0.5 * tol, even)) {
            r->SetStartPoint(sg->PointAtStart());
            r->SetEndPoint(sg->PointAtEnd());
            const auto* a = ON_NurbsCurve::Cast(r.get());
            const auto* b = ON_NurbsCurve::Cast(sg.get());
            if (a && b && a->CVCount() < b->CVCount()) sg = std::move(r);
        }
    }
    return segs;
}

}  // namespace

bool offsetPlane(const ON_Curve& c, const ON_Plane& cplane, double tol, ON_Plane& out)
{
    if (c.IsLinear(tol)) {
        const ON_3dVector d = unit(c.PointAtEnd() - c.PointAtStart());
        ON_3dVector z = cplane.zaxis - (cplane.zaxis * d) * d;
        if (!z.Unitize()) {
            z = cplane.yaxis - (cplane.yaxis * d) * d;
            z.Unitize();
        }
        out = ON_Plane(c.PointAtStart(), z);
        return out.IsValid();
    }
    ON_Plane pl;
    if (!c.IsPlanar(&pl, tol)) return false;
    if (pl.zaxis * cplane.zaxis < 0) pl.Flip();
    out = pl;
    return true;
}

OffsetSide offsetSideOf(const ON_Curve& c, const ON_Plane& plane, const ON_3dPoint& p)
{
    const ON_3dPoint q = plane.ClosestPointTo(p);
    const double t = closestParameter(c, q);
    const ON_3dPoint on = c.PointAt(t);
    OffsetSide s;
    s.distance = on.DistanceTo(q);
    s.side = (q - on) * leftOf(plane.zaxis, c.TangentAt(t)) >= 0 ? 1 : -1;
    return s;
}

OffsetResult offsetCurve(const ON_Curve& c, const ON_Plane& plane, double dist, OffsetCorner corner, double tol)
{
    return offsetCurve(c, plane, dist, corner, tol, OffsetFit{});
}

OffsetResult offsetCurve(const ON_Curve& c, const ON_Plane& plane, double dist, OffsetCorner corner, double tol, OffsetFit fit)
{
    fit.tol = std::max(fit.tol, tol);
    OffsetResult out;
    const ON_3dVector Z = plane.zaxis;
    const bool closed = c.IsClosed();
    // Each piece offset, with how the original runs at its ends.
    struct Item {
        std::vector<CurvePtr> offs;  // in order along the piece
        ON_3dVector t0, t1;
    };
    std::vector<Item> items;
    for (auto& p : piecesOf(c, tol)) {
        Item it{offsetPiece(*p, Z, dist, tol, fit), unit(p->TangentAt(p->Domain().Min())), unit(p->TangentAt(p->Domain().Max()))};
        if (!it.offs.empty()) items.push_back(std::move(it));
    }
    if (items.empty()) {
        out.why = "Offset that far, nothing would be left of the curve.";
        return out;
    }
    // Corners between neighbours (and round the seam of a closed curve).
    const size_t m = items.size();
    std::vector<std::vector<CurvePtr>> fills(m);
    const bool closedRound = closed && !(m == 1 && items[0].offs.size() == 1 && items[0].offs[0]->IsClosed());
    for (size_t k = 0; k < m; ++k) {
        if (k + 1 == m && !closedRound) break;
        const size_t n = (k + 1) % m;
        if (n == k) break;
        const double turn = ON_CrossProduct(items[k].t1, items[n].t0) * Z;
        if (std::abs(turn) < 1e-9 && items[k].t1 * items[n].t0 > 0) continue;  // smooth: the offsets meet
        fills[k] = joinCorner(items[k].offs.back(), items[n].offs.front(), turn, dist, Z, corner, tol);
    }
    std::vector<CurvePtr> seq;
    std::vector<int> origin;          // per piece of seq: the fitted curve it was cut from, or -1
    std::vector<CurvePtr> wholes;     // those fitted curves, kept whole in case nothing of them goes
    for (size_t k = 0; k < m; ++k) {
        // A free-form offset can loop over itself (offset farther than a bend is tight): split it at its
        // span joints so such a loop shows as pieces crossing each other.
        for (auto& off : items[k].offs) {
            if (!ON_LineCurve::Cast(off.get()) && !ON_ArcCurve::Cast(off.get())) {
                wholes.push_back(CurvePtr(off->DuplicateCurve()));
                for (auto& sp : spansOf(std::move(off))) {
                    seq.push_back(std::move(sp));
                    origin.push_back(int(wholes.size()) - 1);
                }
            } else {
                seq.push_back(std::move(off));
                origin.push_back(-1);
            }
        }
        for (auto& f : fills[k]) {
            seq.push_back(std::move(f));
            origin.push_back(-1);
        }
    }
    // Cut where the offset crosses itself, and drop the parts nearer the curve than the distance
    // (knots from offsetting into tight places).
    const size_t ns = seq.size();
    std::vector<std::vector<double>> cuts(ns);
    // Crumbs shorter than ten tolerances (beside a cusp) are not tested against each other: they would
    // "cross" everywhere. Against the rest they are (a crossing can fall on one).
    std::vector<bool> crumb(ns);
    for (size_t i = 0; i < ns; ++i) crumb[i] = seq[i]->BoundingBox().Diagonal().Length() < 10 * tol;
    for (size_t i = 0; i < ns; ++i) {
        ON_BoundingBox bi = seq[i]->BoundingBox();
        bi.m_min -= ON_3dVector(tol, tol, tol);
        bi.m_max += ON_3dVector(tol, tol, tol);
        for (size_t j = i + 1; j < ns; ++j) {
            if (crumb[i] && crumb[j]) continue;
            ON_BoundingBox overlap = bi;  // Intersection() shrinks the box it is called on
            if (!overlap.Intersection(seq[j]->BoundingBox())) continue;
            const bool next = j == i + 1, wrap = closed && i == 0 && j == ns - 1;
            for (const Crossing& h : crossings(*seq[i], *seq[j], plane, tol)) {
                // Neighbours touch at their shared end: not a crossing.
                if (next && h.p.DistanceTo(seq[i]->PointAtEnd()) <= 10 * tol) continue;
                if (wrap && h.p.DistanceTo(seq[i]->PointAtStart()) <= 10 * tol) continue;
                cuts[i].push_back(h.ta);
                cuts[j].push_back(h.tb);
            }
        }
    }
    // The fitted offset is within half a tolerance of the exact one: a margin of two tolerances keeps
    // every right part, while short stubs past a crossing (only a little nearer) still go.
    const double keepFrom = std::abs(dist) - std::max(2 * fit.tol, 1e-9 * std::abs(dist));
    const Nearness original(piecesOf(c, tol));
    // A fitted curve none of whose pieces is cut or dropped goes back whole (cutting it up and joining
    // it again would only add control points).
    std::vector<bool> touched(wholes.size(), false);
    std::vector<std::pair<CurvePtr, int>> keptFrom;  // kept piece, its fitted curve (or -1)
    for (size_t i = 0; i < ns; ++i) {
        std::sort(cuts[i].begin(), cuts[i].end());
        {  // one cut for crossings found at nearly the same place
            std::vector<double> one;
            for (double t : cuts[i])
                if (one.empty() || seq[i]->PointAt(one.back()).DistanceTo(seq[i]->PointAt(t)) > 10 * tol) one.push_back(t);
            cuts[i] = std::move(one);
        }
        if (!cuts[i].empty() && origin[i] >= 0) touched[size_t(origin[i])] = true;
        CurvePtr rest = std::move(seq[i]);
        std::vector<CurvePtr> parts;
        for (double t : cuts[i]) {
            const ON_Interval d = rest->Domain();
            if (t <= d.Min() + 1e-9 * d.Length() || t >= d.Max() - 1e-9 * d.Length()) continue;
            ON_Curve *l = nullptr, *r = nullptr;
            if (!rest->Split(t, l, r)) {
                delete l;
                delete r;
                continue;
            }
            parts.push_back(CurvePtr(l));
            rest.reset(r);
        }
        parts.push_back(std::move(rest));
        for (auto& p : parts) {
            const ON_3dPoint mid = p->PointAt(p->Domain().Mid());
            if (original.atLeast(mid, keepFrom)) keptFrom.push_back({std::move(p), origin[i]});
            else if (origin[i] >= 0) touched[size_t(origin[i])] = true;
        }
    }
    std::vector<CurvePtr> kept;
    for (size_t i = 0; i < keptFrom.size(); ++i) {
        const int o = keptFrom[i].second;
        if (o >= 0 && !touched[size_t(o)]) {
            if (wholes[size_t(o)]) kept.push_back(std::move(wholes[size_t(o)]));  // once, at its first piece
            continue;
        }
        kept.push_back(std::move(keptFrom[i].first));
    }
    // Chains of what is left, end to start.
    std::vector<std::vector<CurvePtr>> chains;
    for (auto& p : kept) {
        if (!chains.empty() && chains.back().back()->PointAtEnd().DistanceTo(p->PointAtStart()) <= 10 * tol)
            chains.back().push_back(std::move(p));
        else
            chains.emplace_back().push_back(std::move(p));
    }
    // Round the seam of a closed curve: the last chain carries on into the first.
    if (closed && chains.size() > 1 &&
        chains.back().back()->PointAtEnd().DistanceTo(chains.front().front()->PointAtStart()) <= 10 * tol) {
        for (auto& p : chains.front()) chains.back().push_back(std::move(p));
        chains.erase(chains.begin());
    }
    for (auto& ch : chains) {
        if (ch.size() == 1 && ch[0]->IsClosed()) {
            out.curves.push_back(std::move(ch[0]));
            continue;
        }
        const bool loop = ch.front()->PointAtStart().DistanceTo(ch.back()->PointAtEnd()) <= 10 * tol;
        auto segs = refitSmooth(mergeLines(std::move(ch), tol), Z, fit.tol, fit.evenKnots);
        if (loop && segs.size() > 1) {  // the seam may join two lines along one line
            auto* first = ON_LineCurve::Cast(segs.front().get());
            auto* last = ON_LineCurve::Cast(segs.back().get());
            if (first && last && ON_CrossProduct(unit(first->m_line.Direction()), unit(last->m_line.Direction())).Length() < 1e-9 &&
                first->m_line.Direction() * last->m_line.Direction() > 0) {
                first->SetStartPoint(last->m_line.from);
                segs.pop_back();
            }
        }
        double len = 0;
        for (const auto& sgm : segs) len += sgm->PointAtStart().DistanceTo(sgm->PointAtEnd()) + (sgm->IsLinear(tol) ? 0 : tol);
        if (len <= 10 * tol && !loop) continue;
        if (segs.size() == 1) {  // one piece: itself (a loop closed exactly), not wrapped in a polycurve
            if (loop && !segs[0]->IsClosed()) segs[0]->SetEndPoint(segs[0]->PointAtStart());
            out.curves.push_back(std::move(segs[0]));
            continue;
        }
        for (size_t i = 1; i < segs.size(); ++i) segs[i]->SetStartPoint(segs[i - 1]->PointAtEnd());  // no gaps inside
        if (auto cv = curveFromSegments(std::move(segs), loop)) {
            if (loop && !cv->IsClosed()) cv->SetEndPoint(cv->PointAtStart());  // ends that met within tolerance
            out.curves.push_back(std::move(cv));
        }
    }
    if (out.curves.empty()) out.why = "Offset that far, nothing would be left of the curve.";
    return out;
}

}  // namespace dn
