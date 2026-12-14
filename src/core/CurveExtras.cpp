// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveExtras.h"

#include <algorithm>
#include <cmath>

#include "core/CurveTools.h"
#include "core/SurfaceTools.h"

namespace dn {

// ---------------------------------------------------------------- fitting

std::unique_ptr<ON_NurbsCurve> fitPointFunction(const PointFunction& f, double t0, double t1, double tol)
{
    // Points of f, more where the curve through them strays (between two of them) from f by more than tol / 2; at most
    // a few hundred (the curve through them is solved whole).
    constexpr size_t kMaxPoints = 400;
    std::vector<double> ts;
    for (int i = 0; i <= 8; ++i) ts.push_back(t0 + (t1 - t0) * i / 8);
    std::unique_ptr<ON_NurbsCurve> best;
    for (int round = 0; round < 16; ++round) {
        std::vector<ON_3dPoint> pts;
        std::vector<double> used;
        for (double t : ts) {
            ON_3dPoint p;
            if (!f(t, p) || !p.IsValid()) return nullptr;
            if (!pts.empty() && p.DistanceTo(pts.back()) <= ON_ZERO_TOLERANCE) continue;
            pts.push_back(p);
            used.push_back(t);
        }
        if (pts.size() < 2) return nullptr;
        auto c = curveThroughPoints(pts, 3, false);
        if (!c) return best;
        // The curve passes point i at its running distance along the points (curveThroughPoints' parameters).
        std::vector<double> at{0};
        for (size_t i = 1; i < pts.size(); ++i) at.push_back(at.back() + pts[i].DistanceTo(pts[i - 1]));
        std::vector<double> next;
        bool fine = true;
        for (size_t i = 0; i + 1 < used.size(); ++i) {
            next.push_back(used[i]);
            const double tm = 0.5 * (used[i] + used[i + 1]);
            ON_3dPoint mid;
            if (!f(tm, mid)) return nullptr;
            // The nearest point of the curve's span between the two (golden section along it).
            double lo = at[i], hi = at[i + 1];
            for (int k = 0; k < 60; ++k) {
                const double m1 = hi - 0.618 * (hi - lo), m2 = lo + 0.618 * (hi - lo);
                if (c->PointAt(m1).DistanceTo(mid) < c->PointAt(m2).DistanceTo(mid)) hi = m2;
                else lo = m1;
            }
            if (c->PointAt(0.5 * (lo + hi)).DistanceTo(mid) > 0.5 * tol) {
                fine = false;
                next.push_back(tm);
            }
        }
        next.push_back(used.back());
        best = std::move(c);
        if (fine || next.size() > kMaxPoints) return best;
        ts = std::move(next);
    }
    return best;
}

// ---------------------------------------------------------------- Crv2View

std::optional<ON_3dVector> viewDirection(const ON_Curve& c, const ON_3dVector& other, const ON_Plane& cplane, double tol)
{
    if (!c.IsLinear(tol)) {
        ON_Plane pl;
        if (!c.IsPlanar(&pl, tol)) return std::nullopt;
        return pl.zaxis;
    }
    ON_3dVector along = c.PointAtEnd() - c.PointAtStart();
    if (!along.Unitize()) return std::nullopt;
    ON_3dVector o = other;
    const bool hasOther = o.IsValid() && o.Unitize();
    // Square to the line: the construction plane's normal, then the world axes; of those, the one least like the other
    // curve's direction (the construction plane's first when they tie).
    std::optional<ON_3dVector> best;
    double bestScore = -1;
    for (const ON_3dVector& a : {cplane.zaxis, ON_3dVector::ZAxis, ON_3dVector::YAxis, ON_3dVector::XAxis}) {
        if (std::abs(a * along) > 1e-6) continue;
        const double score = hasOther ? ON_CrossProduct(a, o).Length() : 1.0;
        if (score > bestScore + 1e-9) bestScore = score, best = a;
    }
    if (best) return best;
    // A line square to none of them: square to it, in the plane of it and the other direction's normal.
    if (hasOther) {
        ON_3dVector n = ON_CrossProduct(along, o);
        ON_3dVector d = ON_CrossProduct(n, along);
        if (d.Unitize()) return d;
    }
    return std::nullopt;
}

namespace {

// A stretch of a curve along which its coordinate g = c . w only rises or only falls.
struct MonotonePiece {
    double t0 = 0, t1 = 0;  // t0 at the lower coordinate
    double lo = 0, hi = 0;
};

std::vector<MonotonePiece> monotonePieces(const ON_Curve& c, const ON_3dVector& w)
{
    auto g = [&](double t) { return ON_3dVector(c.PointAt(t)) * w; };
    const ON_Interval dom = c.Domain();
    constexpr int n = 400;
    std::vector<double> ts, gs;
    for (int i = 0; i <= n; ++i) {
        ts.push_back(dom.ParameterAt(double(i) / n));
        gs.push_back(g(ts.back()));
    }
    // Turning places: where the samples rise then fall (or fall then rise), found exactly between their neighbours.
    std::vector<double> cuts{dom.Min()};
    for (int i = 1; i < n; ++i) {
        const double a = gs[size_t(i)] - gs[size_t(i - 1)], b = gs[size_t(i + 1)] - gs[size_t(i)];
        if (a * b >= 0 && !(a == 0 && b != 0)) continue;
        const bool isMax = a > 0 || b < 0;
        double lo = ts[size_t(i - 1)], hi = ts[size_t(i + 1)];
        for (int k = 0; k < 80; ++k) {  // golden section on g (or -g)
            const double m1 = hi - 0.618 * (hi - lo), m2 = lo + 0.618 * (hi - lo);
            const bool left = isMax ? g(m1) > g(m2) : g(m1) < g(m2);
            (left ? hi : lo) = left ? m2 : m1;
        }
        const double t = 0.5 * (lo + hi);
        if (t - cuts.back() > 1e-9 * dom.Length()) cuts.push_back(t);
    }
    if (dom.Max() - cuts.back() > 1e-9 * dom.Length()) cuts.push_back(dom.Max());
    else cuts.back() = dom.Max();
    std::vector<MonotonePiece> out;
    for (size_t i = 0; i + 1 < cuts.size(); ++i) {
        const double ga = g(cuts[i]), gb = g(cuts[i + 1]);
        MonotonePiece p;
        p.t0 = ga <= gb ? cuts[i] : cuts[i + 1];
        p.t1 = ga <= gb ? cuts[i + 1] : cuts[i];
        p.lo = std::min(ga, gb), p.hi = std::max(ga, gb);
        out.push_back(p);
    }
    return out;
}

// The parameter of a monotone piece where g = lambda.
double parameterAt(const ON_Curve& c, const ON_3dVector& w, const MonotonePiece& p, double lambda)
{
    double a = p.t0, b = p.t1;  // g(a) <= lambda <= g(b)
    for (int k = 0; k < 100; ++k) {
        const double m = 0.5 * (a + b);
        if (ON_3dVector(c.PointAt(m)) * w < lambda) a = m;
        else b = m;
        if (std::abs(b - a) < 1e-15 * (1 + std::abs(a))) break;
    }
    return 0.5 * (a + b);
}

}  // namespace

std::vector<std::unique_ptr<ON_Curve>> curveFrom2Views(const ON_Curve& c1, const ON_3dVector& d1In, const ON_Curve& c2,
                                                       const ON_3dVector& d2In, double tol, std::string& why)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    ON_3dVector d1 = d1In, d2 = d2In;
    ON_3dVector w = ON_CrossProduct(d1, d2);
    if (!d1.Unitize() || !d2.Unitize() || !w.Unitize() || ON_CrossProduct(d1, d2).Length() < 1e-6) {
        why = "The two curves were drawn looking the same way (their planes are parallel): pick curves drawn in two different views.";
        return out;
    }
    const auto pieces1 = monotonePieces(c1, w), pieces2 = monotonePieces(c2, w);
    const double a = d1 * d1, b = d1 * d2, cc = d2 * d2, det = a * cc - b * b;
    for (const auto& p1 : pieces1)
        for (const auto& p2 : pieces2) {
            const double lo = std::max(p1.lo, p2.lo), hi = std::min(p1.hi, p2.hi);
            if (hi - lo <= tol) continue;
            // At coordinate lambda along w: the point of each curve there, and where the line through each along its
            // view direction meets the other's (both lie in the plane g = lambda).
            PointFunction f = [&](double lambda, ON_3dPoint& x) {
                const ON_3dPoint A = c1.PointAt(parameterAt(c1, w, p1, lambda));
                const ON_3dPoint B = c2.PointAt(parameterAt(c2, w, p2, lambda));
                const ON_3dVector e = B - A;
                const double s = (cc * (e * d1) - b * (e * d2)) / det;
                const double r = (b * (e * d1) - a * (e * d2)) / det;
                x = 0.5 * ((A + s * d1) + (B + r * d2));
                return x.IsValid();
            };
            if (auto c = fitPointFunction(f, lo, hi, tol)) out.push_back(std::move(c));
        }
    if (out.empty()) why = "The two curves cover nothing in common (seen across both views).";
    return out;
}

// ---------------------------------------------------------------- ArcBlend

CurveEnd curveEndNear(const ON_Curve& c, const ON_3dPoint& pick)
{
    CurveEnd e;
    const bool end = pick.DistanceTo(c.PointAtEnd()) < pick.DistanceTo(c.PointAtStart());
    e.atEnd = end;
    e.point = end ? c.PointAtEnd() : c.PointAtStart();
    e.out = end ? c.TangentAt(c.Domain().Max()) : -c.TangentAt(c.Domain().Min());
    e.out.Unitize();
    return e;
}

namespace {

std::unique_ptr<ON_Curve> arcOrLine(const ON_3dPoint& from, const ON_3dVector& dir, const ON_3dPoint& to)
{
    ON_3dVector chord = to - from;
    if (chord.Length() <= ON_ZERO_TOLERANCE) return nullptr;
    ON_3dVector u = chord, t = dir;
    u.Unitize();
    t.Unitize();
    if (ON_CrossProduct(u, t).Length() < 1e-10) return std::make_unique<ON_LineCurve>(from, to);
    ON_Arc arc;
    if (!arc.Create(from, dir, to)) return std::make_unique<ON_LineCurve>(from, to);
    return std::make_unique<ON_ArcCurve>(arc);
}

}  // namespace

ArcBlendResult arcBlend(const CurveEnd& a, const CurveEnd& b, double ratio)
{
    ArcBlendResult r;
    if (!(ratio > 0) || a.point.DistanceTo(b.point) <= ON_ZERO_TOLERANCE) return r;
    ON_3dVector t0 = a.out, t1 = -b.out;  // leaving the first, arriving into the second
    if (!t0.Unitize() || !t1.Unitize()) return r;
    const ON_3dVector v = b.point - a.point;
    // Tangent lengths: the first arc's (ra) and the second's (rb = ra / ratio), the two tangent lines meeting at
    // Q0 = P0 + ra t0 and Q1 = P1 - rb t1 a distance ra + rb apart.
    const ON_3dVector w = ratio * t0 + t1;
    const double A = 2 * ratio * (t0 * t1 - 1), B = v * w, C = v * v;
    double rb = 0;
    if (std::abs(A) < 1e-12) {
        if (B <= 1e-12) return r;
        rb = C / (2 * B);
    } else {
        const double disc = B * B - A * C;
        if (disc < 0) return r;
        rb = (B - std::sqrt(disc)) / A;
    }
    if (!(rb > 0)) return r;
    const double ra = ratio * rb;
    const ON_3dPoint q0 = a.point + ra * t0, q1 = b.point - rb * t1;
    const ON_3dPoint join = q0 + (ra / (ra + rb)) * (q1 - q0);
    auto first = arcOrLine(a.point, t0, join);
    auto second = arcOrLine(join, q1 - q0, b.point);
    auto pc = std::make_unique<ON_PolyCurve>();
    if (first) pc->Append(first.release());
    if (second) pc->Append(second.release());
    if (pc->Count() == 0 || !pc->IsValid()) return r;
    r.curve = std::move(pc);
    r.join = join;
    return r;
}

double arcBlendRatioNear(const CurveEnd& a, const CurveEnd& b, const ON_3dPoint& p)
{
    auto distance = [&](double logRatio) {
        const auto r = arcBlend(a, b, std::exp(logRatio));
        return r.curve ? r.join.DistanceTo(p) : ON_DBL_MAX;
    };
    const double lo = std::log(0.02), hi = std::log(50.0);
    double best = 0, bestD = distance(0);
    constexpr int n = 120;
    for (int i = 0; i <= n; ++i) {
        const double x = lo + (hi - lo) * i / n;
        const double d = distance(x);
        if (d < bestD) bestD = d, best = x;
    }
    double l = best - (hi - lo) / n, h = best + (hi - lo) / n;
    for (int k = 0; k < 50; ++k) {
        const double m1 = h - 0.618 * (h - l), m2 = l + 0.618 * (h - l);
        if (distance(m1) < distance(m2)) h = m2;
        else l = m1;
    }
    return std::exp(0.5 * (l + h));
}

// ---------------------------------------------------------------- ContinueCurve

std::unique_ptr<ON_NurbsCurve> continueCurve(const ON_Curve& c, bool atEnd, const std::vector<ON_3dPoint>& points)
{
    auto n = std::make_unique<ON_NurbsCurve>();
    if (!c.GetNurbForm(*n) || n->IsClosed() || n->IsPeriodic()) return nullptr;
    if (points.empty()) return n;
    if (!atEnd) n->Reverse();
    n->ClampEnd(2);
    const int p = n->Degree(), N = n->CVCount(), K = n->KnotCount(), k = int(points.size());
    // Old knots without the end's repeats (one end knot kept), then one knot for each new point, the last repeated to
    // clamp the end. The step for each: the knot span the old control polygon gives per unit length, times the new
    // point's distance from the one before.
    double polygon = 0;
    for (int i = 1; i < N; ++i) {
        ON_3dPoint a, b;
        n->GetCV(i - 1, a);
        n->GetCV(i, b);
        polygon += a.DistanceTo(b);
    }
    const double perLength = polygon > ON_ZERO_TOLERANCE ? n->Domain().Length() / polygon : 1.0;
    std::vector<double> knots;
    for (int i = 0; i <= K - p; ++i) knots.push_back(n->Knot(i));
    ON_3dPoint last;
    n->GetCV(N - 1, last);
    std::vector<double> added;
    double e = knots.back();
    for (const ON_3dPoint& q : points) {
        const double d = q.DistanceTo(last);
        if (d <= ON_ZERO_TOLERANCE) return nullptr;  // two points at the same place
        e += d * perLength;
        added.push_back(e);
        last = q;
    }
    for (int i = 0; i + 1 < k; ++i) knots.push_back(added[size_t(i)]);
    for (int i = 0; i < p; ++i) knots.push_back(added.back());
    auto out = std::make_unique<ON_NurbsCurve>(n->Dimension(), n->IsRational(), n->Order(), N + k);
    for (int i = 0; i < N; ++i) {
        ON_4dPoint cv;
        n->GetCV(i, cv);
        out->SetCV(i, cv);
    }
    for (int i = 0; i < k; ++i) out->SetCV(N + i, ON_4dPoint(points[size_t(i)].x, points[size_t(i)].y, points[size_t(i)].z, 1.0));
    if (int(knots.size()) != out->KnotCount()) return nullptr;
    for (int i = 0; i < out->KnotCount(); ++i) out->SetKnot(i, knots[size_t(i)]);
    if (!atEnd) out->Reverse();
    return out->IsValid() ? std::move(out) : nullptr;
}

// ---------------------------------------------------------------- OffsetNormal

std::unique_ptr<ON_Curve> offsetNormal(const ON_Curve& c, const ON_BrepFace& face, double distance, double tol)
{
    const ON_Surface* s = face.SurfaceOf();
    if (!s) return nullptr;
    const bool flip = face.m_bRev;
    double u = 0, v = 0;
    PointFunction f = [&](double t, ON_3dPoint& x) {
        const ON_3dPoint p = c.PointAt(t);
        nearestOnSurface(*s, p, u, v);
        ON_3dVector n = s->NormalAt(u, v);
        if (!n.Unitize()) return false;
        if (flip) n = -n;
        x = p + distance * n;
        return true;
    };
    // Each smooth stretch of the curve fitted on its own (a corner stays a corner).
    std::vector<double> breaks{c.Domain().Min()};
    double t = c.Domain().Min();
    while (c.GetNextDiscontinuity(ON::continuity::G1_continuous, t, c.Domain().Max(), &t)) breaks.push_back(t);
    if (c.Domain().Max() - breaks.back() > 1e-12) breaks.push_back(c.Domain().Max());
    std::vector<std::unique_ptr<ON_Curve>> parts;
    for (size_t i = 0; i + 1 < breaks.size(); ++i) {
        auto part = fitPointFunction(f, breaks[i], breaks[i + 1], tol);
        if (!part) return nullptr;
        parts.push_back(std::move(part));
    }
    if (parts.empty()) return nullptr;
    if (parts.size() == 1) return std::move(parts.front());
    auto pc = std::make_unique<ON_PolyCurve>();
    for (auto& p : parts) pc->AppendAndMatch(p.release());
    return pc->IsValid() ? std::move(pc) : nullptr;
}

std::unique_ptr<ON_Brep> ruledBetween(const ON_Curve& a, const ON_Curve& b)
{
    auto srf = std::make_unique<ON_NurbsSurface>();
    if (!srf->CreateRuledSurface(a, b)) return nullptr;
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* s = srf.release();
    if (!brep->Create(s)) {
        delete s;
        return nullptr;
    }
    return brep->IsValid() ? std::move(brep) : nullptr;
}

}  // namespace dn
