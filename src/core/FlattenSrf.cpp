// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "FlattenSrf.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/SoftEdit.h"

namespace dn {

namespace {

double edgeLength(const ON_Brep& b, int e)
{
    std::unique_ptr<ON_Curve> c(b.m_E[e].DuplicateCurve());
    return c ? curveLength(*c) : 0;
}

// Which surface parameter is constant along a trim (0: u, 1: v), or -1 when neither is.
int constantOn(const ON_BrepTrim& t)
{
    const ON_2dPoint p0 = t.PointAtStart(), p1 = t.PointAtEnd(), pm = t.PointAt(t.Domain().Mid());
    const ON_Surface* s = t.SurfaceOf();
    if (!s) return -1;
    for (int dir = 0; dir < 2; ++dir) {
        const double e = 1e-9 * (1 + s->Domain(dir).Length());
        if (std::abs(p0[dir] - p1[dir]) <= e && std::abs(p0[dir] - pm[dir]) <= e) return dir;
    }
    return -1;
}

// The trim of edge e on face f, if any.
const ON_BrepTrim* trimOn(const ON_Brep& b, int e, int f)
{
    for (int i = 0; i < b.m_E[e].m_ti.Count(); ++i)
        if (b.m_T[b.m_E[e].m_ti[i]].FaceIndexOf() == f) return &b.m_T[b.m_E[e].m_ti[i]];
    return nullptr;
}

// Both edges on one face, as its two opposite sides (constant in the same parameter, at different values): the
// parameter they are constant in, their values, and the range along both. False otherwise.
struct Across {
    const ON_Surface* s = nullptr;
    int dir = 0;      // the parameter constant along the edges
    double a = 0, b = 0;
    ON_Interval along;
};
bool acrossOneFace(const ON_Brep& br, int ea, int eb, Across& out)
{
    for (int i = 0; i < br.m_E[ea].m_ti.Count(); ++i) {
        const int ti = br.m_E[ea].m_ti[i];
        const int f = br.m_T[ti].FaceIndexOf();
        const ON_BrepTrim* ta = &br.m_T[ti];
        const ON_BrepTrim* tb = trimOn(br, eb, f);
        if (!tb) continue;
        const int da = constantOn(*ta), db = constantOn(*tb);
        if (da < 0 || da != db) continue;
        const double ca = ta->PointAtStart()[da], cb = tb->PointAtStart()[db];
        const ON_Surface* s = br.m_F[f].SurfaceOf();
        if (!s || std::abs(ca - cb) <= 1e-9 * (1 + s->Domain(da).Length())) continue;
        const int other = 1 - da;
        ON_Interval ra(ta->PointAtStart()[other], ta->PointAtEnd()[other]), rb(tb->PointAtStart()[other], tb->PointAtEnd()[other]);
        ra.MakeIncreasing(), rb.MakeIncreasing();
        ON_Interval both;
        if (!both.Intersection(ra, rb) || !(both.Length() > 0)) continue;
        out = {s, da, ca, cb, both};
        return true;
    }
    return false;
}

ON_3dPoint at(const Across& x, double side, double t) { return x.dir == 0 ? x.s->PointAt(side, t) : x.s->PointAt(t, side); }

// The point at distances ra from X and rb from Y in the plane, on the side of XY away from Z (or, without Z, to the
// left going from X to Y).
ON_2dPoint third(const ON_2dPoint& X, const ON_2dPoint& Y, double ra, double rb, const ON_2dPoint* Z)
{
    ON_2dVector d = Y - X;
    const double L = d.Length();
    if (!(L > 1e-14)) return X + ON_2dVector(ra, 0);
    d = d / L;
    const double x = (ra * ra - rb * rb + L * L) / (2 * L);
    const double h = std::sqrt(std::max(0.0, ra * ra - x * x));
    const ON_2dVector n(-d.y, d.x);
    double side = 1;
    if (Z) {
        const ON_2dVector z = *Z - X;
        side = (z.x * n.x + z.y * n.y) > 0 ? -1 : 1;
    }
    return X + x * d + side * h * n;
}

}  // namespace

double defaultFlattenSpacing(const ON_Brep& a, int ea, const ON_Brep& b, int eb)
{
    const double L = std::max(edgeLength(a, ea), edgeLength(b, eb)) / 50;
    if (!(L > 0)) return 1;
    const double p = std::pow(10.0, std::floor(std::log10(L)));
    for (double m : {5.0, 2.0, 1.0})
        if (m * p <= L * (1 + 1e-9)) return m * p;
    return p;
}

FlattenResult flattenEdges(const ON_Brep& a, int ea, const ON_Brep& b, int eb, double spacing, double tol)
{
    FlattenResult r;
    if (ea < 0 || ea >= a.m_E.Count() || eb < 0 || eb >= b.m_E.Count()) {
        r.why = "Those are not edges.";
        return r;
    }
    if (&a == &b && ea == eb) {
        r.why = "Select two different edges.";
        return r;
    }
    if (!(spacing > 0)) {
        r.why = "The spacing must be more than 0.";
        return r;
    }
    std::unique_ptr<ON_Curve> A(a.m_E[ea].DuplicateCurve()), B(b.m_E[eb].DuplicateCurve());
    if (!A || !B) {
        r.why = "Those edges could not be read.";
        return r;
    }
    const double la = curveLength(*A), lb = curveLength(*B);
    const int n = std::clamp(int(std::ceil(std::max(la, lb) / spacing)), 2, 20000);
    r.samples = n + 1;
    std::vector<ON_3dPoint> P(static_cast<size_t>(n + 1)), Q(static_cast<size_t>(n + 1));
    // The length along each edge from one point to the next (the chords between them are a little shorter).
    std::vector<double> alongP(static_cast<size_t>(n), 0), alongQ(static_cast<size_t>(n), 0);
    Across x;
    if (&a == &b && acrossOneFace(a, ea, eb, x)) {
        // Across the face: the same place along it on both sides.
        r.acrossFace = true;
        for (int k = 0; k <= n; ++k) {
            const double t = x.along.ParameterAt(double(k) / n);
            P[size_t(k)] = at(x, x.a, t), Q[size_t(k)] = at(x, x.b, t);
            // The way across the face between them against the straight rung.
            double way = 0;
            ON_3dPoint prev = P[size_t(k)];
            for (int i = 1; i <= 64; ++i) {
                const ON_3dPoint q = at(x, x.a + (x.b - x.a) * i / 64, t);
                way += prev.DistanceTo(q), prev = q;
            }
            if (way > tol) r.across = std::max(r.across, 1 - P[size_t(k)].DistanceTo(Q[size_t(k)]) / way);
            if (k < n) {
                const double t1 = x.along.ParameterAt(double(k + 1) / n);
                ON_3dPoint pa = P[size_t(k)], pb = Q[size_t(k)];
                for (int i = 1; i <= 16; ++i) {
                    const double ti = t + (t1 - t) * i / 16;
                    const ON_3dPoint na = at(x, x.a, ti), nb = at(x, x.b, ti);
                    alongP[size_t(k)] += pa.DistanceTo(na), alongQ[size_t(k)] += pb.DistanceTo(nb);
                    pa = na, pb = nb;
                }
            }
        }
    } else {
        // By length: as far along each (as a share of it). Closed ones start at the nearest points; the second turned
        // round when that keeps the rungs from crossing.
        auto pointAt = [](const ON_Curve& c, double s) {
            const auto t = parametersAtLengths(c, {s * curveLength(c)});
            return c.PointAt(t.empty() ? c.Domain().ParameterAt(s) : t[0]);
        };
        auto pointsAlong = [&](const ON_Curve& c, std::vector<ON_3dPoint>& out) {
            const double L = curveLength(c);
            std::vector<double> at;
            for (int k = 0; k <= n; ++k) at.push_back(L * k / n);
            const auto ts = parametersAtLengths(c, at);
            for (int k = 0; k <= n; ++k) out[size_t(k)] = c.PointAt(size_t(k) < ts.size() ? ts[size_t(k)] : c.Domain().ParameterAt(double(k) / n));
        };
        if (A->IsClosed() && B->IsClosed()) {
            // B's seam moved to its point nearest A's start.
            double best = ON_DBL_MAX, bt = B->Domain()[0];
            for (int i = 0; i < 720; ++i) {
                const double t = B->Domain().ParameterAt(i / 720.0);
                const double d = B->PointAt(t).DistanceTo(A->PointAtStart());
                if (d < best) best = d, bt = t;
            }
            B->ChangeClosedCurveSeam(bt);
            // Going the same way round: the points a little way along each nearer that way.
            if (pointAt(*A, 0.05).DistanceTo(pointAt(*B, 0.95)) < pointAt(*A, 0.05).DistanceTo(pointAt(*B, 0.05))) {
                B->Reverse();
                B->ChangeClosedCurveSeam(B->Domain()[0]);
            }
        } else if (A->PointAtStart().DistanceTo(B->PointAtEnd()) + A->PointAtEnd().DistanceTo(B->PointAtStart()) <
                   A->PointAtStart().DistanceTo(B->PointAtStart()) + A->PointAtEnd().DistanceTo(B->PointAtEnd()))
            B->Reverse();
        pointsAlong(*A, P), pointsAlong(*B, Q);
        const double lA = curveLength(*A), lB = curveLength(*B);
        std::fill(alongP.begin(), alongP.end(), lA / n), std::fill(alongQ.begin(), alongQ.end(), lB / n);
    }
    // The strip laid out: rung 0 up the y axis, then each cell's two triangles (across the shorter diagonal), each new
    // point on the far side of the triangle before it.
    std::vector<ON_2dPoint> p(static_cast<size_t>(n + 1)), q(static_cast<size_t>(n + 1));
    p[0] = ON_2dPoint(0, 0);
    q[0] = ON_2dPoint(0, P[0].DistanceTo(Q[0]));
    // A point on the side of rung k the strip came from (for rung 0: -x, so the strip goes on to +x).
    ON_2dPoint behind(-1, 0.5 * q[0].y);
    for (int k = 0; k < n; ++k) {
        const ON_3dPoint &P0 = P[size_t(k)], &P1 = P[size_t(k + 1)], &Q0 = Q[size_t(k)], &Q1 = Q[size_t(k + 1)];
        const ON_2dPoint &p0 = p[size_t(k)], &q0 = q[size_t(k)];
        const ON_2dPoint back = behind;
        // Along the edges, their own length; a diagonal lengthened to match (as across a rectangle).
        const double sp = alongP[size_t(k)], sq = alongQ[size_t(k)];
        const double grow = 0.5 * ((sp * sp - P0.DistanceToSquared(P1)) + (sq * sq - Q0.DistanceToSquared(Q1)));
        auto diag = [&](const ON_3dPoint& u, const ON_3dPoint& v) { return std::sqrt(std::max(0.0, u.DistanceToSquared(v) + grow)); };
        if (P0.DistanceTo(Q1) <= P1.DistanceTo(Q0)) {
            // Triangles P0 Q0 Q1, then P0 Q1 P1.
            const ON_2dPoint q1 = third(p0, q0, diag(P0, Q1), sq, &back);
            const ON_2dPoint p1 = third(p0, q1, sp, Q1.DistanceTo(P1), &q0);
            q[size_t(k + 1)] = q1, p[size_t(k + 1)] = p1;
        } else {
            // Triangles P0 Q0 P1, then P1 Q0 Q1.
            const ON_2dPoint p1 = third(p0, q0, sp, diag(Q0, P1), &back);
            const ON_2dPoint q1 = third(p1, q0, P1.DistanceTo(Q1), sq, &p0);
            p[size_t(k + 1)] = p1, q[size_t(k + 1)] = q1;
        }
        // Behind rung k + 1: the middle of rung k.
        behind = ON_2dPoint(0.5 * (p0.x + q0.x), 0.5 * (p0.y + q0.y));
    }
    // The outline: the first edge laid out, across at the far end, the second back, across at the near end.
    auto smooth = [&](const std::vector<ON_2dPoint>& pts) -> std::unique_ptr<ON_Curve> {
        std::vector<ON_3dPoint> v;
        for (const auto& t : pts)
            if (v.empty() || ON_3dPoint(t.x, t.y, 0).DistanceTo(v.back()) > 1e-9) v.emplace_back(t.x, t.y, 0);
        if (v.size() < 2) return nullptr;
        return curveThroughPoints(v, v.size() >= 4 ? 3 : 1, false);
    };
    auto first2 = smooth(p);
    std::vector<ON_2dPoint> qr(q.rbegin(), q.rend());
    auto second2 = smooth(qr);
    if (!first2 || !second2) {
        r.why = "The edges are too short to lay out.";
        return r;
    }
    auto pc = std::make_unique<ON_PolyCurve>();
    auto add = [&](ON_Curve* c) {
        if (pc->Count() > 0) c->SetStartPoint(pc->PointAtEnd());
        pc->AppendAndMatch(c);
    };
    add(first2.release());
    const ON_3dPoint pe(p.back().x, p.back().y, 0), qe(q.back().x, q.back().y, 0), ps(p[0].x, p[0].y, 0), qs(q[0].x, q[0].y, 0);
    if (pe.DistanceTo(qe) > tol) add(new ON_LineCurve(pe, qe));
    add(second2.release());
    if (qs.DistanceTo(ps) > tol) add(new ON_LineCurve(qs, ps));
    if (!pc->IsClosed()) pc->SetEndPoint(pc->PointAtStart());
    r.outline = std::move(pc);
    return r;
}

}  // namespace dn
