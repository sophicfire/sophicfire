// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveMath.h"

#include <algorithm>
#include <cmath>

namespace dn {

namespace {

// Parameters that split `c` into pieces small enough to search: per span, `perSpan` pieces.
std::vector<double> sampleParameters(const ON_Curve& c, int perSpan)
{
    std::vector<double> ts;
    const int spans = c.SpanCount();
    std::vector<double> knots(size_t(std::max(spans, 0) + 1));
    if (spans > 0 && c.GetSpanVector(knots.data())) {
        ts.push_back(knots[0]);
        for (int s = 0; s < spans; ++s)
            for (int i = 1; i <= perSpan; ++i) ts.push_back(knots[s] + (knots[s + 1] - knots[s]) * i / perSpan);
    } else {
        const ON_Interval d = c.Domain();
        for (int i = 0; i <= 4 * perSpan; ++i) ts.push_back(d.ParameterAt(double(i) / (4 * perSpan)));
    }
    return ts;
}

double clampTo(const ON_Interval& d, double t) { return std::clamp(t, d.Min(), d.Max()); }

// Newton on f(t) = (C(t) - p) . C'(t) = 0, starting at t, kept inside the domain.
double refineClosest(const ON_Curve& c, const ON_3dPoint& p, double t)
{
    const ON_Interval d = c.Domain();
    for (int i = 0; i < 40; ++i) {
        ON_3dPoint P;
        ON_3dVector D1, D2;
        if (!c.Ev2Der(t, P, D1, D2)) break;
        const ON_3dVector r = P - p;
        const double f = r * D1, fp = D1 * D1 + r * D2;
        if (std::abs(fp) < 1e-300) break;
        const double next = clampTo(d, t - f / fp);
        if (std::abs(next - t) <= 1e-15 * (1 + std::abs(t))) {
            t = next;
            break;
        }
        t = next;
    }
    return t;
}

// The nearest point of the piece [lo, hi] (no kink inside it): by Newton from the chord's nearest point; where that leaves
// the piece or ends farther away, by narrowing the piece down.
double narrowClosest(const ON_Curve& c, const ON_3dPoint& p, double lo, double hi)
{
    auto dist = [&](double t) { return c.PointAt(t).DistanceTo(p); };
    double s = 0;
    ON_Line(c.PointAt(lo), c.PointAt(hi)).ClosestPointTo(p, &s);
    const double t0 = lo + (hi - lo) * std::clamp(s, 0.0, 1.0), n = refineClosest(c, p, t0);
    if (n >= lo && n <= hi && dist(n) <= dist(t0)) return n;
    constexpr double g = 0.6180339887498949;
    double a = lo, b = hi, x = b - g * (b - a), y = a + g * (b - a), dx = dist(x), dy = dist(y);
    for (int i = 0; i < 50; ++i) {
        if (dx <= dy) b = y, y = x, dy = dx, x = b - g * (b - a), dx = dist(x);
        else a = x, x = y, dx = dy, y = a + g * (b - a), dy = dist(y);
    }
    double best = dx <= dy ? x : y;
    for (double t : {lo, hi, t0})
        if (dist(t) < dist(best)) best = t;
    return best;
}

}  // namespace

double closestParameter(const ON_Curve& c, const ON_3dPoint& p)
{
    if (const auto* l = ON_LineCurve::Cast(&c)) {
        double t = 0;
        l->m_line.ClosestPointTo(p, &t);
        return l->Domain().ParameterAt(std::clamp(t, 0.0, 1.0));
    }
    const auto ts = sampleParameters(c, 16);
    std::vector<ON_3dPoint> at;
    for (double t : ts) at.push_back(c.PointAt(t));
    // Refine the few best samples (a point can be nearly as close to two parts of a curve).
    std::vector<std::pair<double, double>> cand;  // distance, parameter
    for (size_t i = 0; i < ts.size(); ++i) cand.push_back({at[i].DistanceTo(p), ts[i]});
    std::sort(cand.begin(), cand.end());
    double best = c.Domain().Min(), bestD = ON_DBL_MAX;
    for (size_t i = 0; i < std::min<size_t>(4, cand.size()); ++i) {
        const double t = refineClosest(c, p, cand[i].second);
        const double d = c.PointAt(t).DistanceTo(p);
        if (d < bestD) {
            bestD = d;
            best = t;
        }
    }
    // By a kink (a polyline's corner) that is not enough: the best samples can all be on the wrong side of it (where the
    // samples stand closer together), and Newton can jump from side to side and end farther away than it began. So the
    // pieces between samples whose chords come nearer than what was found are searched too.
    std::vector<std::pair<double, size_t>> near;  // distance to the chord, piece
    for (size_t i = 0; i + 1 < ts.size(); ++i) {
        const double d = ON_Line(at[i], at[i + 1]).MinimumDistanceTo(p);
        if (d < bestD * (1 - 1e-9) - 1e-12) near.push_back({d, i});
    }
    const size_t tries = std::min<size_t>(4, near.size());
    std::partial_sort(near.begin(), near.begin() + std::ptrdiff_t(tries), near.end());
    for (size_t k = 0; k < tries && near[k].first < bestD; ++k) {
        const size_t i = near[k].second;
        const double t = narrowClosest(c, p, ts[i], ts[i + 1]);
        const double d = c.PointAt(t).DistanceTo(p);
        if (d < bestD * (1 - 1e-9) - 1e-12) bestD = d, best = t;
    }
    for (double t : {c.Domain().Min(), c.Domain().Max()})
        if (c.PointAt(t).DistanceTo(p) < bestD) {
            bestD = c.PointAt(t).DistanceTo(p);
            best = t;
        }
    return best;
}

std::vector<CurveHit> intersectCurves(const ON_Curve& a, const ON_Curve& b, double tol)
{
    const auto sa = sampleParameters(a, 24), sb = sampleParameters(b, 24);
    std::vector<ON_3dPoint> pa, pb;
    for (double t : sa) pa.push_back(a.PointAt(t));
    for (double t : sb) pb.push_back(b.PointAt(t));
    // A piece's box, grown a little: a curve can bulge past the chord between its samples.
    auto box = [&](const std::vector<ON_3dPoint>& pts, size_t i) {
        ON_BoundingBox bb;
        bb.Set(pts[i - 1], false);
        bb.Set(pts[i], true);
        const double grow = 0.25 * pts[i - 1].DistanceTo(pts[i]) + tol;
        bb.m_min -= ON_3dVector(grow, grow, grow);
        bb.m_max += ON_3dVector(grow, grow, grow);
        return bb;
    };
    std::vector<ON_BoundingBox> ba, bbx;
    for (size_t i = 1; i < pa.size(); ++i) ba.push_back(box(pa, i));
    for (size_t j = 1; j < pb.size(); ++j) bbx.push_back(box(pb, j));

    const ON_Interval da = a.Domain(), db = b.Domain();
    std::vector<CurveHit> hits;
    for (size_t i = 0; i < ba.size(); ++i)
        for (size_t j = 0; j < bbx.size(); ++j) {
            if (!ba[i].IsValid() || !bbx[j].IsValid()) continue;
            ON_BoundingBox both;
            if (!both.Intersection(ba[i], bbx[j])) continue;
            // Start from the closest points of the two chords.
            double u = 0.5, v = 0.5;
            {
                const ON_Line la(pa[i], pa[i + 1]), lb(pb[j], pb[j + 1]);
                double s = 0, t = 0;
                if (ON_Intersect(la, lb, &s, &t)) {
                    u = std::clamp(s, 0.0, 1.0);
                    v = std::clamp(t, 0.0, 1.0);
                }
            }
            double s = sa[i] + u * (sa[i + 1] - sa[i]), t = sb[j] + v * (sb[j + 1] - sb[j]);
            // Gauss-Newton on F(s, t) = A(s) - B(t): minimises the distance, reaching 0 at a crossing
            // and the touching point at a tangency.
            for (int k = 0; k < 60; ++k) {
                ON_3dPoint A, B;
                ON_3dVector dA, dB;
                if (!a.Ev1Der(s, A, dA) || !b.Ev1Der(t, B, dB)) break;
                const ON_3dVector F = A - B;
                const double m11 = dA * dA, m12 = -(dA * dB), m22 = dB * dB;
                const double g1 = dA * F, g2 = -(dB * F);
                const double det = m11 * m22 - m12 * m12;
                double ds, dt;
                if (std::abs(det) > 1e-30 * (1 + m11 * m22)) {
                    ds = -(m22 * g1 - m12 * g2) / det;
                    dt = -(m11 * g2 - m12 * g1) / det;
                } else {  // parallel tangents: move each along its own tangent
                    ds = m11 > 0 ? -g1 / m11 : 0;
                    dt = m22 > 0 ? -g2 / m22 : 0;
                }
                const double ns = clampTo(da, s + ds), nt = clampTo(db, t + dt);
                const bool done = std::abs(ns - s) <= 1e-15 * (1 + std::abs(s)) && std::abs(nt - t) <= 1e-15 * (1 + std::abs(t));
                s = ns;
                t = nt;
                if (done) break;
            }
            const ON_3dPoint A = a.PointAt(s), B = b.PointAt(t);
            if (A.DistanceTo(B) > tol) continue;
            const ON_3dPoint p = 0.5 * (A + B);
            if (std::any_of(hits.begin(), hits.end(), [&](const CurveHit& h) { return h.point.DistanceTo(p) <= tol; }))
                continue;
            hits.push_back({s, t, p});
        }
    std::sort(hits.begin(), hits.end(), [](const CurveHit& x, const CurveHit& y) { return x.ta < y.ta; });
    return hits;
}

namespace {
// 5-point Gauss-Legendre over one piece [a, b], added term by term to `len` (so arcLength sums its pieces in the order
// it always did, to the last bit).
void addPieceLength(const ON_Curve& c, double a, double b, double& len)
{
    static const double x[5] = {0, -0.5384693101056831, 0.5384693101056831, -0.9061798459386640, 0.9061798459386640};
    static const double w[5] = {0.5688888888888889, 0.4786286704993665, 0.4786286704993665, 0.2369268850561891,
                                0.2369268850561891};
    const double h = 0.5 * (b - a), m = 0.5 * (a + b);
    for (int k = 0; k < 5; ++k) len += w[k] * h * c.DerivativeAt(m + h * x[k]).Length();
}
// The length of one piece holding no sample parameter inside it: what arcLength gives for it.
double pieceLength(const ON_Curve& c, double a, double b)
{
    double len = 0;
    addPieceLength(c, a, b, len);
    return len;
}
}  // namespace

double arcLength(const ON_Curve& c, double t0, double t1)
{
    if (t1 < t0) std::swap(t0, t1);
    // 5-point Gauss-Legendre on each of 8 pieces per span (or of 64 pieces without spans).
    std::vector<double> ts = sampleParameters(c, 8);
    std::vector<double> cuts = {t0};
    for (double t : ts)
        if (t > t0 && t < t1) cuts.push_back(t);
    cuts.push_back(t1);
    double len = 0;
    for (size_t i = 1; i < cuts.size(); ++i) addPieceLength(c, cuts[i - 1], cuts[i], len);
    return len;
}

double middleParameter(const ON_Curve& c)
{
    const ON_Interval d = c.Domain();
    const double half = 0.5 * arcLength(c, d.Min(), d.Max());
    // Bisection, then Newton (d length / dt = |C'|).
    double lo = d.Min(), hi = d.Max();
    for (int i = 0; i < 30; ++i) {
        const double m = 0.5 * (lo + hi);
        if (arcLength(c, d.Min(), m) < half) lo = m;
        else hi = m;
    }
    double t = 0.5 * (lo + hi);
    for (int i = 0; i < 8; ++i) {
        const double speed = c.DerivativeAt(t).Length();
        if (speed <= 0) break;
        t = clampTo(d, t - (arcLength(c, d.Min(), t) - half) / speed);
    }
    return t;
}

ArcLengthTable arcLengthTable(const ON_Curve& c)
{
    // The lengths at sample parameters (per span, so kinks fall on samples).
    ArcLengthTable t;
    const ON_Interval d = c.Domain();
    t.ts = sampleParameters(c, 8);
    if (t.ts.empty() || t.ts.front() > d.Min()) t.ts.insert(t.ts.begin(), d.Min());
    if (t.ts.back() < d.Max()) t.ts.push_back(d.Max());
    t.acc = {0};
    for (size_t i = 1; i < t.ts.size(); ++i) t.acc.push_back(t.acc.back() + pieceLength(c, t.ts[i - 1], t.ts[i]));
    return t;
}

std::vector<double> parametersAtLengths(const ON_Curve& c, const std::vector<double>& lengths)
{
    return parametersAtLengths(c, arcLengthTable(c), lengths);
}

std::vector<double> parametersAtLengths(const ON_Curve& c, const ArcLengthTable& table, const std::vector<double>& lengths)
{
    // Within the piece of the table holding each length: bisection and Newton (d length / dt = |C'|).
    // Card 38B: every length measured here lies inside one sample piece, so it is one Gauss sum (pieceLength): calling
    // arcLength for each re-sampled the whole curve each time, quadratic in its spans (a fitted curve of a few hundred
    // spans took tens of milliseconds per length, minutes for a node placing a thousand bricks).
    const ON_Interval d = c.Domain();
    const std::vector<double>& ts = table.ts;
    const std::vector<double>& acc = table.acc;
    if (ts.size() < 2 || acc.size() != ts.size()) return std::vector<double>(lengths.size(), d.Min());
    const double total = acc.back();
    std::vector<double> out;
    for (double want : lengths) {
        want = std::clamp(want, 0.0, total);
        if (want <= 0) {
            out.push_back(d.Min());
            continue;
        }
        if (want >= total) {
            out.push_back(d.Max());
            continue;
        }
        const size_t i = size_t(std::upper_bound(acc.begin(), acc.end(), want) - acc.begin());  // acc[i-1] <= want < acc[i]
        const double a = ts[i - 1], b = ts[i], base = acc[i - 1];
        double lo = a, hi = b;
        for (int k = 0; k < 20; ++k) {
            const double m = 0.5 * (lo + hi);
            if (base + pieceLength(c, a, m) < want) lo = m;
            else hi = m;
        }
        double t = 0.5 * (lo + hi);
        for (int k = 0; k < 6; ++k) {
            const double speed = c.DerivativeAt(t).Length();
            if (!(speed > 0)) break;
            const double next = std::clamp(t - (base + pieceLength(c, a, t) - want) / speed, a, b);
            if (std::abs(next - t) <= 1e-15 * std::max(1.0, std::abs(t))) break;
            t = next;
        }
        out.push_back(t);
    }
    return out;
}

}  // namespace dn
