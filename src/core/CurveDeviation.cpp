// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveDeviation.h"

#include <algorithm>
#include <cmath>

#include "core/CurveMath.h"

namespace dn {

namespace {

struct Probe {
    double t = 0;       // on the shorter curve
    double distance = 0;
    ON_3dPoint p, q;    // on the shorter curve, its nearest on the other
    bool inside = true; // alongside the other (not past its ends)
};

Probe probe(const ON_Curve& s, const ON_Curve& l, double t, double tol)
{
    Probe r;
    r.t = t;
    r.p = s.PointAt(t);
    const double u = closestParameter(l, r.p);
    r.q = l.PointAt(u);
    r.distance = r.p.DistanceTo(r.q);
    const ON_Interval d = l.Domain();
    if (!l.IsClosed() && (u <= d[0] || u >= d[1])) {
        ON_3dVector tan = l.TangentAt(u);
        r.inside = std::abs((r.p - r.q) * tan) <= tol;
    }
    return r;
}

std::vector<double> spansOf(const ON_Curve& c)
{
    const int n = c.SpanCount();
    std::vector<double> k(size_t(std::max(n, 0) + 1));
    if (n <= 0 || !c.GetSpanVector(k.data())) return {c.Domain()[0], c.Domain()[1]};
    return k;
}

// The extreme (largest when `most`) of the distance between t0 and t1, by golden section.
Probe refine(const ON_Curve& s, const ON_Curve& l, double t0, double t1, bool most, double tol)
{
    const double g = 0.5 * (std::sqrt(5.0) - 1);
    auto better = [most](const Probe& x, const Probe& y) { return most ? x.distance > y.distance : x.distance < y.distance; };
    Probe x1 = probe(s, l, t1 - g * (t1 - t0), tol), x2 = probe(s, l, t0 + g * (t1 - t0), tol);
    const double small = 1e-13 * std::max(1.0, s.Domain().Length());
    for (int i = 0; i < 100 && t1 - t0 > small; ++i) {
        if (better(x1, x2)) {
            t1 = x2.t;
            x2 = x1;
            x1 = probe(s, l, t1 - g * (t1 - t0), tol);
        } else {
            t0 = x1.t;
            x1 = x2;
            x2 = probe(s, l, t0 + g * (t1 - t0), tol);
        }
    }
    return better(x1, x2) ? x1 : x2;
}

}  // namespace

namespace {

// From points along `s` to `l` only; marks as (point on the first given curve, point on the second).
CurveDeviation oneWay(const ON_Curve& s, const ON_Curve& l, bool swapped, double tol)
{
    CurveDeviation r;
    // Evenly along each span: at least 16 a span, 200 in all.
    const std::vector<double> k = spansOf(s);
    const int spans = int(k.size()) - 1;
    const int per = std::max(16, (200 + spans - 1) / std::max(spans, 1));
    std::vector<Probe> probes;
    for (int i = 0; i < spans; ++i)
        for (int j = (i == 0 ? 0 : 1); j <= per; ++j) probes.push_back(probe(s, l, k[size_t(i)] + (k[size_t(i) + 1] - k[size_t(i)]) * j / per, tol));
    if (probes.empty()) return r;
    size_t inside = 0;
    for (const Probe& p : probes) inside += p.inside;
    r.overlapping = inside > 0;
    r.overlap = r.overlapping ? double(inside) / probes.size() : 1;
    auto counts = [&](const Probe& p) { return p.inside || !r.overlapping; };
    int iMax = -1, iMin = -1;
    for (size_t i = 0; i < probes.size(); ++i) {
        if (!counts(probes[i])) continue;
        if (iMax < 0 || probes[i].distance > probes[size_t(iMax)].distance) iMax = int(i);
        if (iMin < 0 || probes[i].distance < probes[size_t(iMin)].distance) iMin = int(i);
    }
    if (iMax < 0) return r;
    // Closer in, between the neighbours of each, kept to the part that counts.
    auto around = [&](int i, bool most) {
        const double t0 = probes[size_t(std::max(i - 1, 0))].t, t1 = probes[std::min<size_t>(size_t(i) + 1, probes.size() - 1)].t;
        Probe best = refine(s, l, t0, t1, most, tol);
        if (!counts(best) || (most ? best.distance < probes[size_t(i)].distance : best.distance > probes[size_t(i)].distance)) best = probes[size_t(i)];
        return best;
    };
    auto mark = [&](const Probe& p) {
        DeviationMark m;
        m.a = swapped ? p.q : p.p;
        m.b = swapped ? p.p : p.q;
        m.distance = p.distance;
        return m;
    };
    r.largest = mark(around(iMax, true));
    r.smallest = mark(around(iMin, false));
    const size_t step = std::max<size_t>(1, probes.size() / 100);
    for (size_t i = 0; i < probes.size(); i += step)
        if (counts(probes[i])) r.hairs.push_back(mark(probes[i]));
    r.ok = true;
    return r;
}

}  // namespace

CurveDeviation curveDeviation(const ON_Curve& a, const ON_Curve& b, double tol)
{
    // Both ways (a point of one curve far from the other may be near the other's points the other way round): the
    // larger largest and the smaller smallest. How much overlaps, and the hairs, along the shorter curve.
    const double la = arcLength(a, a.Domain()[0], a.Domain()[1]), lb = arcLength(b, b.Domain()[0], b.Domain()[1]);
    const bool bShorter = lb < la;
    CurveDeviation fromShort = bShorter ? oneWay(b, a, true, tol) : oneWay(a, b, false, tol);
    const CurveDeviation fromLong = bShorter ? oneWay(a, b, false, tol) : oneWay(b, a, true, tol);
    if (!fromShort.ok) return fromShort;
    // The longer curve's points past the shorter one's ends do not count (when they lie alongside at all).
    if (fromLong.ok && fromShort.overlapping == fromLong.overlapping) {
        if (fromLong.largest.distance > fromShort.largest.distance) fromShort.largest = fromLong.largest;
        if (fromLong.smallest.distance < fromShort.smallest.distance) fromShort.smallest = fromLong.smallest;
    }
    return fromShort;
}

}  // namespace dn
