// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "CurveConvert.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveCorners.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"

namespace dn {

namespace {

using Segs = std::vector<std::unique_ptr<ON_Curve>>;

double distanceToSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

double distanceToArc(const ON_3dPoint& p, const ON_Arc& arc)
{
    double t = 0;
    if (!arc.ClosestPointTo(p, &t)) return p.DistanceTo(arc.StartPoint());
    return p.DistanceTo(arc.PointAt(t));
}

ON_3dVector tangentAt(const ON_Curve& c, double t, int side)
{
    ON_3dPoint p;
    ON_3dVector d;
    c.Ev1Der(t, p, d, side);
    if (!d.Unitize()) d = c.TangentAt(t);
    return d;
}

// ---- lines

void toLines(const ON_Curve& c, double t0, double t1, const ConvertOptions& o, int depth, std::vector<ON_3dPoint>& pts, double& dev)
{
    const ON_3dPoint a = c.PointAt(t0), b = c.PointAt(t1);
    const double len = a.DistanceTo(b);
    double worst = 0;
    const int n = 24;
    for (int i = 1; i < n; ++i) worst = std::max(worst, distanceToSegment(c.PointAt(t0 + (t1 - t0) * i / n), a, b));
    bool split = worst > o.tolerance;
    if (o.maxLength > 0 && len > o.maxLength) split = true;
    if (o.angle > 0 && len > 0) {
        // The chord turns from the curve's own direction at each end by about half the angle between neighbours.
        const ON_3dVector ch = (b - a) / len;
        const double e0 = std::acos(std::clamp(ch * tangentAt(c, t0, 1), -1.0, 1.0));
        const double e1 = std::acos(std::clamp(ch * tangentAt(c, t1, -1), -1.0, 1.0));
        if (std::max(e0, e1) > 0.5 * o.angle) split = true;
    }
    if (o.minLength > 0 && len < 2 * o.minLength) split = false;
    if (split && depth < 40) {
        const double tm = 0.5 * (t0 + t1);
        toLines(c, t0, tm, o, depth + 1, pts, dev);
        toLines(c, tm, t1, o, depth + 1, pts, dev);
        return;
    }
    dev = std::max(dev, worst);
    pts.push_back(b);
}

// ---- arcs

// The pair of arcs from p0 (leaving along t0) to p1 (arriving along t1), tangent to each other where they meet, with
// equal tangent lengths at both ends. A straight run gives one line. False when there is none.
bool biarc(const ON_3dPoint& p0, const ON_3dVector& t0, const ON_3dPoint& p1, const ON_3dVector& t1, Segs& out)
{
    const ON_3dVector v = p1 - p0;
    const double len = v.Length();
    if (len <= 0) return false;
    if (std::abs((v / len) * t0) > 1 - 1e-12 && std::abs((v / len) * t1) > 1 - 1e-12 && (v * t0) > 0) {
        out.push_back(std::make_unique<ON_LineCurve>(p0, p1));
        return true;
    }
    const ON_3dVector t = t0 + t1;
    const double a = t * t - 4, b = v * t, c = v * v;
    double d = 0;
    if (std::abs(a) < 1e-12) {
        if (std::abs(b) < 1e-300) return false;
        d = c / (2 * b);
    } else {
        const double disc = b * b - a * c;
        if (disc < 0) return false;
        const double r = std::sqrt(disc), d1 = (b + r) / a, d2 = (b - r) / a;
        d = d1 > 0 && (d2 <= 0 || d1 < d2) ? d1 : d2;
    }
    if (!(d > 0)) return false;
    const ON_3dPoint q0 = p0 + d * t0, q1 = p1 - d * t1, m = 0.5 * (q0 + q1);
    ON_3dVector tm = q1 - q0;
    if (!tm.Unitize()) return false;
    auto piece = [&](const ON_3dPoint& from, const ON_3dVector& dir, const ON_3dPoint& to) -> std::unique_ptr<ON_Curve> {
        ON_3dVector ch = to - from;
        if (ch.Length() <= 0) return nullptr;
        if (ON_CrossProduct(ch / ch.Length(), dir).Length() < 1e-9) return std::make_unique<ON_LineCurve>(from, to);
        ON_Arc arc;
        if (!arc.Create(from, dir, to) || !arc.IsValid()) return nullptr;
        return std::make_unique<ON_ArcCurve>(arc);
    };
    auto a1 = piece(p0, t0, m), a2 = piece(m, tm, p1);
    if (!a1 || !a2) return false;
    out.push_back(std::move(a1));
    out.push_back(std::move(a2));
    return true;
}

double distanceToPiece(const ON_3dPoint& p, const ON_Curve& s)
{
    ON_Arc arc;
    if (const auto* ac = ON_ArcCurve::Cast(&s)) return distanceToArc(p, ac->m_arc);
    return distanceToSegment(p, s.PointAtStart(), s.PointAtEnd());
}

double arcLength(const ON_Curve& s)
{
    if (const auto* ac = ON_ArcCurve::Cast(&s)) return ac->m_arc.Length();
    return s.PointAtStart().DistanceTo(s.PointAtEnd());
}

void toArcs(const ON_Curve& c, double t0, double t1, const ConvertOptions& o, int depth, Segs& out, double& dev)
{
    const ON_3dPoint p0 = c.PointAt(t0), p1 = c.PointAt(t1);
    Segs pair;
    double worst = 0;
    bool ok = biarc(p0, tangentAt(c, t0, 1), p1, tangentAt(c, t1, -1), pair);
    if (ok) {
        const int n = 24;
        for (int i = 1; i < n; ++i) {
            const ON_3dPoint q = c.PointAt(t0 + (t1 - t0) * i / n);
            double best = 1e300;
            for (const auto& s : pair) best = std::min(best, distanceToPiece(q, *s));
            worst = std::max(worst, best);
        }
        // And the other way: the arcs' middles near the curve (an arc bulging away between the samples).
        for (const auto& s : pair) {
            for (double f : {0.25, 0.5, 0.75}) {
                const ON_3dPoint q = s->PointAt(s->Domain().ParameterAt(f));
                double tc = closestParameter(c, q);
                tc = std::clamp(tc, std::min(t0, t1), std::max(t0, t1));
                worst = std::max(worst, q.DistanceTo(c.PointAt(tc)));
            }
            if (const auto* ac = ON_ArcCurve::Cast(s.get()); ac && ac->m_arc.AngleRadians() > ON_PI) ok = false;
        }
    }
    bool split = !ok || worst > o.tolerance;
    if (ok && o.maxLength > 0)
        for (const auto& s : pair) split = split || arcLength(*s) > o.maxLength;
    if (ok && o.minLength > 0 && p0.DistanceTo(p1) < 2 * o.minLength) split = false;
    if (split && depth < 40) {
        const double tm = 0.5 * (t0 + t1);
        toArcs(c, t0, tm, o, depth + 1, out, dev);
        toArcs(c, tm, t1, o, depth + 1, out, dev);
        return;
    }
    if (!ok) {  // nothing better: a line
        out.push_back(std::make_unique<ON_LineCurve>(p0, p1));
        return;
    }
    dev = std::max(dev, worst);
    for (auto& s : pair) out.push_back(std::move(s));
}

bool isLine(const ON_Curve& c, double tol) { return ON_LineCurve::Cast(&c) || (!c.IsClosed() && c.IsLinear(tol)); }

}  // namespace

ConvertResult convertCurve(const ON_Curve& c, const ConvertOptions& o, double docTol)
{
    ConvertResult r;
    const double angleTol = ON_PI / 180;
    const auto pieces = piecesAtCorners(c, docTol, angleTol, false);
    Segs segs;
    for (const auto& p : pieces) {
        const ON_Interval d = p->Domain();
        if (o.simplifyInput && isLine(*p, docTol) && !(o.maxLength > 0 && p->PointAtStart().DistanceTo(p->PointAtEnd()) > o.maxLength)) {
            segs.push_back(std::make_unique<ON_LineCurve>(p->PointAtStart(), p->PointAtEnd()));
            continue;
        }
        ON_Arc arc;
        if (o.arcs && o.simplifyInput && p->IsArc(nullptr, &arc, docTol) && !(o.maxLength > 0 && arc.Length() > o.maxLength)) {
            segs.push_back(std::make_unique<ON_ArcCurve>(arc));
            continue;
        }
        if (!o.arcs) {
            std::vector<ON_3dPoint> pts{p->PointAtStart()};
            // A closed piece is cut in two first (a chord from a point to itself says nothing).
            if (p->IsClosed()) {
                toLines(*p, d.Min(), d.Mid(), o, 0, pts, r.deviation);
                toLines(*p, d.Mid(), d.Max(), o, 0, pts, r.deviation);
            } else {
                toLines(*p, d.Min(), d.Max(), o, 0, pts, r.deviation);
            }
            for (size_t i = 0; i + 1 < pts.size(); ++i) segs.push_back(std::make_unique<ON_LineCurve>(pts[i], pts[i + 1]));
        } else if (p->IsClosed()) {
            toArcs(*p, d.Min(), d.Mid(), o, 0, segs, r.deviation);
            toArcs(*p, d.Mid(), d.Max(), o, 0, segs, r.deviation);
        } else {
            toArcs(*p, d.Min(), d.Max(), o, 0, segs, r.deviation);
        }
    }
    for (const auto& s : segs) (ON_ArcCurve::Cast(s.get()) ? r.arcs : r.lines)++;
    if (segs.empty()) {
        r.why = "The curve could not be converted.";
        return r;
    }
    r.curve = segs.size() == 1 ? std::move(segs[0]) : curveFromSegments(std::move(segs), c.IsClosed());
    if (!r.curve) r.why = "The converted pieces could not be put together.";
    return r;
}

SimplifyResult simplifyCurve(const ON_Curve& c, double tol)
{
    SimplifyResult r;
    const auto pieces = piecesAtCorners(c, tol, ON_PI / 180, true);
    bool changed = false;
    Segs segs;
    for (const auto& p : pieces) {
        if (ON_LineCurve::Cast(p.get())) {
            segs.push_back(std::unique_ptr<ON_Curve>(p->DuplicateCurve()));
            continue;
        }
        if (const auto* ac = ON_ArcCurve::Cast(p.get())) {
            segs.push_back(std::make_unique<ON_ArcCurve>(ac->m_arc));
            continue;
        }
        if (isLine(*p, tol)) {
            segs.push_back(std::make_unique<ON_LineCurve>(p->PointAtStart(), p->PointAtEnd()));
            changed = true;
            continue;
        }
        ON_Arc arc;
        if (p->IsArc(nullptr, &arc, tol)) {
            ON_ArcCurve a(arc);
            // The arc as the piece runs.
            if (a.PointAtStart().DistanceTo(p->PointAtStart()) > tol && !p->IsClosed()) a.Reverse();
            segs.push_back(std::make_unique<ON_ArcCurve>(a));
            changed = true;
            continue;
        }
        segs.push_back(std::unique_ptr<ON_Curve>(p->DuplicateCurve()));
    }
    // Lines in a row along one line, arcs in a row on one circle: one each.
    Segs merged;
    for (auto& s : segs) {
        if (!merged.empty()) {
            ON_Curve& last = *merged.back();
            const auto *la = ON_LineCurve::Cast(&last), *lb = ON_LineCurve::Cast(s.get());
            if (la && lb) {
                ON_3dVector u = la->m_line.Direction(), w = lb->m_line.Direction();
                if (u.Unitize() && w.Unitize() && u * w > 1 - 1e-9 && la->m_line.to.DistanceTo(lb->m_line.from) <= tol &&
                    distanceToSegment(la->m_line.to, la->m_line.from, lb->m_line.to) <= tol) {
                    merged.back() = std::make_unique<ON_LineCurve>(la->m_line.from, lb->m_line.to);
                    changed = true;
                    continue;
                }
            }
            const auto *aa = ON_ArcCurve::Cast(&last), *ab = ON_ArcCurve::Cast(s.get());
            if (aa && ab && !aa->IsClosed() && !ab->IsClosed()) {
                const ON_Arc &x = aa->m_arc, &y = ab->m_arc;
                const bool sameCircle = x.Center().DistanceTo(y.Center()) <= tol && std::abs(x.Radius() - y.Radius()) <= tol &&
                                        x.Normal() * y.Normal() > 1 - 1e-9;
                if (sameCircle && x.EndPoint().DistanceTo(y.StartPoint()) <= tol && x.AngleRadians() + y.AngleRadians() < 2 * ON_PI - 1e-9) {
                    ON_Arc z;
                    if (z.Create(x.StartPoint(), x.TangentAt(x.Domain().Min()), y.EndPoint()) && z.IsValid()) {
                        merged.back() = std::make_unique<ON_ArcCurve>(z);
                        changed = true;
                        continue;
                    }
                }
            }
        }
        merged.push_back(std::move(s));
    }
    // A polyline split into lines that stayed lines is not a change, nor a polycurve of lines and arcs.
    if (!changed) return r;
    for (const auto& s : merged) (ON_ArcCurve::Cast(s.get()) ? r.arcs : r.lines)++;
    r.curve = merged.size() == 1 ? std::move(merged[0]) : curveFromSegments(std::move(merged), c.IsClosed());
    return r;
}

}  // namespace dn
