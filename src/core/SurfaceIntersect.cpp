// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SurfaceIntersect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <type_traits>

#include "core/CurveMath.h"
#include "core/Interrupt.h"
#include "core/CurveTools.h"

namespace dn {

namespace {

// ---------------------------------------------------------------- small linear algebra

// Solves the n x n system A x = b in place (Gaussian elimination with partial pivoting).
template <int N> bool solveN(double A[N][N], double b[N])
{
    for (int c = 0; c < N; ++c) {
        int piv = c;
        for (int r = c + 1; r < N; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-300) return false;
        if (piv != c) {
            for (int k = 0; k < N; ++k) std::swap(A[c][k], A[piv][k]);
            std::swap(b[c], b[piv]);
        }
        for (int r = c + 1; r < N; ++r) {
            const double f = A[r][c] / A[c][c];
            for (int k = c; k < N; ++k) A[r][k] -= f * A[c][k];
            b[r] -= f * b[c];
        }
    }
    for (int r = N - 1; r >= 0; --r) {
        double s = b[r];
        for (int k = r + 1; k < N; ++k) s -= A[r][k] * b[k];
        b[r] = s / A[r][r];
    }
    return true;
}

// ---------------------------------------------------------------- faces

struct Face {
    int index = -1;
    const ON_Surface* s = nullptr;
    ON_Interval du, dv;
    bool trimmed = false;
    std::vector<std::vector<ON_2dPoint>> loops;  // trims in (u, v), for inside tests
    std::vector<const ON_Curve*> edges;          // the trims' edges in space (card NODEGAP: where a trace ends)
    ON_BoundingBox box;
};

std::vector<ON_2dPoint> loopPolygon(const ON_Surface& s, const ON_BrepLoop& loop, double tol)
{
    std::vector<ON_2dPoint> poly;
    for (int ti = 0; ti < loop.TrimCount(); ++ti) {
        const ON_BrepTrim* t = loop.Trim(ti);
        if (!t) continue;
        const ON_Interval d = t->Domain();
        auto on = [&](double tp) { return s.PointAt(t->PointAt(tp).x, t->PointAt(tp).y); };
        int n = 1;
        for (bool ok = false; !ok && n < 4096;) {
            ok = true;
            for (int i = 0; i < n && ok; ++i) {
                const double a = d.ParameterAt(double(i) / n), c = d.ParameterAt(double(i + 1) / n);
                if (on(0.5 * (a + c)).DistanceTo(0.5 * (on(a) + on(c))) > tol) ok = false;
                // Card 77S: and the polygon is straight in (u, v): on a flat face not evenly parametrized (a trapezoid) a
                // trim straight in space curves there, and the chord between its ends lay 0.08 m off the edge at 12 m: a
                // section stopped short of the corner and stayed open.
                const ON_3dPoint qa = t->PointAt(a), qc = t->PointAt(c);
                for (double f : {0.25, 0.5, 0.75}) {
                    const ON_3dPoint q = t->PointAt(a + f * (c - a));
                    double at = 0;
                    if (!ON_Line(qa, qc).ClosestPointTo(q, &at)) continue;
                    const ON_3dPoint m = ON_Line(qa, qc).PointAt(std::clamp(at, 0.0, 1.0));  // a straight trim: q itself
                    if (s.PointAt(m.x, m.y).DistanceTo(s.PointAt(q.x, q.y)) > tol) ok = false;
                }
            }
            if (!ok) n *= 2;
        }
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = t->PointAt(d.ParameterAt(double(i) / n));
            poly.push_back(ON_2dPoint(p.x, p.y));
        }
    }
    return poly;
}

Face makeFace(const ON_Brep& b, int fi, double tol)
{
    Face f;
    f.index = fi;
    const ON_BrepFace& face = b.m_F[fi];
    f.s = face.SurfaceOf();
    f.du = f.s->Domain(0);
    f.dv = f.s->Domain(1);
    f.trimmed = !b.FaceIsSurface(fi);
    for (int li = 0; li < face.LoopCount(); ++li)
        if (const ON_BrepLoop* l = face.Loop(li)) {
            if (f.trimmed) f.loops.push_back(loopPolygon(*f.s, *l, tol));
            for (int ti = 0; ti < l->TrimCount(); ++ti)
                if (const ON_BrepTrim* t = l->Trim(ti); t && t->Edge()) f.edges.push_back(t->Edge());
        }
    f.box = face.BoundingBox();
    return f;
}

bool insideLoops(const std::vector<std::vector<ON_2dPoint>>& loops, double u, double v)
{
    bool in = false;
    for (const auto& poly : loops)
        for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++)
            if ((poly[i].y > v) != (poly[j].y > v) &&
                u < (poly[j].x - poly[i].x) * (v - poly[i].y) / (poly[j].y - poly[i].y) + poly[i].x)
                in = !in;
    return in;
}

bool inDomain(const Face& f, double u, double v)
{
    const double eu = 1e-12 * f.du.Length(), ev = 1e-12 * f.dv.Length();
    return u >= f.du.Min() - eu && u <= f.du.Max() + eu && v >= f.dv.Min() - ev && v <= f.dv.Max() + ev;
}

bool valid(const Face& f, double u, double v)
{
    if (!inDomain(f, u, v)) return false;
    return !f.trimmed || insideLoops(f.loops, u, v);
}

// ---------------------------------------------------------------- points on both surfaces

struct Q {
    double p[4];  // u, v on A; s, t on B
};

struct Eval {
    ON_3dPoint a, b;
    ON_3dVector au, av, bs, bt;
};

Eval evaluate(const Face& A, const Face& B, const Q& q)
{
    Eval e;
    A.s->Ev1Der(q.p[0], q.p[1], e.a, e.au, e.av);
    B.s->Ev1Der(q.p[2], q.p[3], e.b, e.bs, e.bt);
    return e;
}

void clampTo(const Face& A, const Face& B, Q& q)
{
    q.p[0] = std::clamp(q.p[0], A.du.Min(), A.du.Max());
    q.p[1] = std::clamp(q.p[1], A.dv.Min(), A.dv.Max());
    q.p[2] = std::clamp(q.p[2], B.du.Min(), B.du.Max());
    q.p[3] = std::clamp(q.p[3], B.dv.Min(), B.dv.Max());
}

// A point on both surfaces near q (the shortest step: 3 equations, 4 unknowns).
bool settle(const Face& A, const Face& B, Q& q, double tol)
{
    for (int it = 0; it < 40; ++it) {
        const Eval e = evaluate(A, B, q);
        const ON_3dVector F = e.a - e.b;
        if (F.Length() < 1e-11 * (1 + ON_3dVector(e.a).Length())) return true;
        const ON_3dVector cols[4] = {e.au, e.av, -e.bs, -e.bt};
        // J J^T y = -F, dx = J^T y.
        double M[3][3] = {{0}}, r[3] = {-F.x, -F.y, -F.z};
        for (const auto& c : cols) {
            const double v[3] = {c.x, c.y, c.z};
            for (int i = 0; i < 3; ++i)
                for (int j = 0; j < 3; ++j) M[i][j] += v[i] * v[j];
        }
        if (!solveN<3>(M, r)) return false;
        for (int k = 0; k < 4; ++k) q.p[k] += cols[k].x * r[0] + cols[k].y * r[1] + cols[k].z * r[2];
        clampTo(A, B, q);
    }
    const Eval e = evaluate(A, B, q);
    return e.a.DistanceTo(e.b) < tol * 1e-3;
}

// A point on both surfaces and on the plane through `target` square to `dir` (one point of a curve).
bool settleOnPlane(const Face& A, const Face& B, Q& q, const ON_3dPoint& target, const ON_3dVector& dir)
{
    for (int it = 0; it < 40; ++it) {
        const Eval e = evaluate(A, B, q);
        const ON_3dVector F = e.a - e.b;
        const double g = (e.a - target) * dir;
        if (F.Length() < 1e-11 * (1 + ON_3dVector(e.a).Length()) && std::abs(g) < 1e-11 * (1 + ON_3dVector(e.a).Length()))
            return true;
        double M[4][4] = {{e.au.x, e.av.x, -e.bs.x, -e.bt.x},
                          {e.au.y, e.av.y, -e.bs.y, -e.bt.y},
                          {e.au.z, e.av.z, -e.bs.z, -e.bt.z},
                          {e.au * dir, e.av * dir, 0, 0}};
        double r[4] = {-F.x, -F.y, -F.z, -g};
        if (!solveN<4>(M, r)) return false;
        double step = 0;
        for (int k = 0; k < 4; ++k) {
            q.p[k] += r[k];
            step += std::abs(r[k]);
        }
        if (!std::isfinite(step)) return false;
    }
    return false;
}

// The direction both surfaces share at a point (zero where they touch tangentially).
ON_3dVector along(const Eval& e)
{
    const ON_3dVector na = ON_CrossProduct(e.au, e.av), nb = ON_CrossProduct(e.bs, e.bt);
    ON_3dVector a = na, b = nb;
    if (!a.Unitize() || !b.Unitize()) return ON_3dVector::ZeroVector;
    ON_3dVector t = ON_CrossProduct(a, b);
    if (t.Length() < 1e-5) return ON_3dVector::ZeroVector;  // tangent: no clear direction
    t.Unitize();
    return t;
}

// Moves q's parameters so its points move by d (least squares on each surface): a predictor step.
Q predict(const Face& A, const Face& B, const Q& q, const ON_3dVector& d)
{
    const Eval e = evaluate(A, B, q);
    auto solve2 = [&](const ON_3dVector& x, const ON_3dVector& y, double& a, double& b) {
        double M[2][2] = {{x * x, x * y}, {x * y, y * y}}, r[2] = {x * d, y * d};
        if (solveN<2>(M, r)) a = r[0], b = r[1];
        else a = b = 0;
    };
    Q n = q;
    double a, b;
    solve2(e.au, e.av, a, b);
    n.p[0] += a;
    n.p[1] += b;
    solve2(e.bs, e.bt, a, b);
    n.p[2] += a;
    n.p[3] += b;
    return n;
}

struct Trace {
    std::vector<ON_3dPoint> pts;
    std::vector<Q> qs;
    bool closed = false;
    bool tangent = false;
};

// Traces from a seed in one direction until it leaves either face or comes back round.
// Card NODEGAP: a trace leaving a trimmed face stops at the trim's polygon, which (at most 4096 points a trim)
// can lie well off the true edge on a long curved trim in a big model (0.01-0.04 off at 60 m in mm), so the
// pieces of a section from neighbouring faces did not meet within the join tolerance. The end is moved along
// the curve to where it meets the nearest edge of either face.
bool snapToEdge(const Face& A, const Face& B, Q& q, double tol)
{
    // Only an end already near an edge (a trim polygon's error), never one inside the faces.
    const double reach = std::max(10 * tol, 1e-6 * std::max(A.box.Diagonal().Length(), B.box.Diagonal().Length()));
    bool moved = false;
    for (int round = 0; round < 8; ++round) {
        const Eval e = evaluate(A, B, q);
        const ON_3dPoint p = e.a;
        double best = ON_DBL_MAX;
        ON_3dPoint on;
        ON_3dVector et;
        for (const Face* f : {&A, &B})
            for (const ON_Curve* c : f->edges) {
                if (c->BoundingBox().MinimumDistanceTo(p) >= best) continue;
                const double t = closestParameter(*c, p);
                const ON_3dPoint x = c->PointAt(t);
                if (x.DistanceTo(p) < best) best = x.DistanceTo(p), on = x, et = c->TangentAt(t);
            }
        if (!(best > 1e-3 * tol) || (round == 0 && best > reach)) return moved;
        // Newton along the curve: it nears the edge at sin(angle between them) per unit of length.
        ON_3dVector T = along(e);
        if (!T.Unitize()) return moved;
        ON_3dVector off = on - p;
        off -= (off * et) * et;  // across the edge, toward it
        const double rate = off.Length() > 0 ? (T * off) / off.Length() : 0;
        if (std::abs(rate) < 1e-3) return moved;  // running along the edge: no crossing to find
        Q m = q;
        if (!settleOnPlane(A, B, m, p + (best / rate) * T, T)) return moved;
        const ON_3dPoint np = evaluate(A, B, m).a;
        // Somewhere else on the curve: keep the end as it was. Card 77S: measured by the angle the edge is crossed at (an
        // edge rising 5 mm a metre, the section 55 mm short of it, was given up at 100 times the way off).
        if (np.DistanceTo(p) > std::max(100 * best, 2 * best / std::abs(rate))) return moved;
        double after = ON_DBL_MAX;
        for (const Face* f : {&A, &B})
            for (const ON_Curve* c : f->edges)
                if (c->BoundingBox().MinimumDistanceTo(np) < after) after = std::min(after, c->PointAt(closestParameter(*c, np)).DistanceTo(np));
        if (!(after < best)) return moved;
        q = m;
        moved = true;
    }
    return moved;
}

// Card 77S: is the curve off the faces halfway from `a` to `b`, two points of it (a notch between them)?
bool notchBetween(const Face& A, const Face& B, const Q& from, const ON_3dPoint& a, const ON_3dPoint& b)
{
    ON_3dVector d = b - a;
    Q mid = from;
    if (!d.Unitize() || !settleOnPlane(A, B, mid, 0.5 * (a + b), d)) return false;
    return !valid(A, mid.p[0], mid.p[1]) || !valid(B, mid.p[2], mid.p[3]);
}

// Card 77S: `stops`: points of the curve on a face's edge (boundarySeeds). A step over one of them ends there when the curve
// is off the faces just past it: a gap in a face narrower than a step (0.3 m across a notch, the steps 2 m) was jumped
// over, the section ran on past the corner and stayed open.
void march(const Face& A, const Face& B, const Q& seed, double sign, double hmax, double tol, Trace& out, bool first,
           const std::vector<Q>& stops = {}, const std::vector<ON_3dPoint>& stopPts = {})
{
    Q q = seed;
    Eval e = evaluate(A, B, q);
    ON_3dVector T = along(e);
    if (T.IsZero()) {
        out.tangent = true;
        return;
    }
    T *= sign;
    const ON_3dPoint start = e.a;
    const ON_3dVector startDir = T;
    ON_3dPoint prev = start;
    double h = hmax / 8, travelled = 0;
    // Far more than any curve on both faces can be: it lies on the smaller one too.
    const double maxLength = 100 * std::min(A.box.Diagonal().Length(), B.box.Diagonal().Length());
    const double hmin = std::max(tol * 1e-3, hmax * 1e-7);
    if (first) {
        out.pts.push_back(e.a);
        out.qs.push_back(q);
    }
    // Set off from an edge, across a notch and not into the faces: the first step could land on its far side.
    {
        size_t next = stops.size();
        double nearest = hmax;
        bool onEdge = false;
        for (size_t i = 0; i < stopPts.size(); ++i) {
            const ON_3dVector v = stopPts[i] - start;
            const double d = v.Length();
            onEdge = onEdge || d <= tol;
            if (d > 2 * tol && d < nearest && v * T > 0.999 * d) next = i, nearest = d;
        }
        if (onEdge && next < stops.size() && notchBetween(A, B, q, start, stopPts[next])) return;
    }
    // The first of `stops` between here and `to` with the curve off the faces just past it: the trace ends there.
    const auto stopIn = [&](const ON_3dPoint& to) {
        const ON_Line step(e.a, to);
        const double len = step.Length(), margin = std::max(tol, 1e-3 * len);
        if (!(len > 2 * margin)) return false;
        size_t stop = stops.size();
        double stopAt = 1;
        for (size_t i = 0; i < stopPts.size(); ++i) {
            double at = 0;
            if (!step.ClosestPointTo(stopPts[i], &at) || at * len < margin || (1 - at) * len < margin || at > stopAt) continue;
            if (step.PointAt(at).DistanceTo(stopPts[i]) > 0.02 * len + tol) continue;  // a step bends less than 5 degrees
            double ahead = margin;  // halfway to the next crossing, when that is nearer (a notch 1.7 mm across)
            for (const ON_3dPoint& o : stopPts)
                if (const double d = (o - stopPts[i]) * T; d > 1e-3 * tol) ahead = std::min(ahead, 0.5 * d);
            Q past = stops[i];
            if (!settleOnPlane(A, B, past, stopPts[i] + ahead * T, T)) continue;
            if (valid(A, past.p[0], past.p[1]) && valid(B, past.p[2], past.p[3])) continue;  // it runs on
            stop = i, stopAt = at;
        }
        if (stop == stops.size()) return false;
        out.pts.push_back(stopPts[stop]);
        out.qs.push_back(stops[stop]);
        return true;
    };
    for (int steps = 0; steps < 20000; ++steps) {
        bool accepted = false;
        while (h >= hmin) {
            Q n = predict(A, B, q, h * T);
            const ON_3dPoint target = e.a + h * T;
            bool ok = settleOnPlane(A, B, n, target, T);
            const bool inside = ok && valid(A, n.p[0], n.p[1]) && valid(B, n.p[2], n.p[3]);
            if (ok && !inside) {
                // Out through an edge or trim: shorten the step until just inside.
                double lo = 0, hi = h;
                Q best = q;
                for (int k = 0; k < 50; ++k) {
                    const double mid = 0.5 * (lo + hi);
                    Q m = predict(A, B, q, mid * T);
                    if (settleOnPlane(A, B, m, e.a + mid * T, T) && valid(A, m.p[0], m.p[1]) && valid(B, m.p[2], m.p[3])) {
                        lo = mid;
                        best = m;
                    } else {
                        hi = mid;
                    }
                }
                if (lo > 0) {
                    snapToEdge(A, B, best, tol);
                    clampTo(A, B, best);
                    const Eval eb = evaluate(A, B, best);
                    if (stopIn(eb.a)) return;  // the last step can jump a notch too
                    out.pts.push_back(eb.a);
                    out.qs.push_back(best);
                }
                return;
            }
            if (ok) {
                const Eval en = evaluate(A, B, n);
                ON_3dVector Tn = along(en);
                if (Tn.IsZero()) {
                    out.tangent = true;
                    return;
                }
                if (Tn * T < 0) Tn = -Tn;
                // Small enough a turn (the curve is followed closely, not jumped across).
                if (Tn * T > std::cos(5.0 * ON_PI / 180) && en.a.DistanceTo(e.a) < 1.5 * h) {
                    if (stopIn(en.a)) return;
                    travelled += en.a.DistanceTo(e.a);
                    prev = e.a;
                    const bool gentle = Tn * T > std::cos(1.0 * ON_PI / 180);
                    q = n;
                    e = en;
                    T = Tn;
                    out.pts.push_back(e.a);
                    out.qs.push_back(q);
                    accepted = true;
                    if (gentle) h = std::min(h * 1.5, hmax);
                    break;
                }
            }
            h *= 0.5;
        }
        if (!accepted) return;
        // Back round to the start: a closed loop. The last step may have passed the start: it counts if
        // the step's segment comes close to it (and the curve is heading the way it set off).
        if (travelled > 4 * h) {
            double t = 0;
            const ON_Line step(prev, e.a);
            step.ClosestPointTo(start, &t);
            const double gap = start.DistanceTo(step.PointAt(std::clamp(t, 0.0, 1.0)));
            // Back at the start in (u, v) too: near it in space but across a closed surface's seam is not round
            // a loop (the curve runs on to the seam, and the trace from the other side meets it there).
            const double span[4] = {A.du.Length(), A.dv.Length(), B.du.Length(), B.dv.Length()};
            bool sameSide = true;
            for (int j = 0; j < 4; ++j) sameSide = sameSide && std::abs(q.p[j] - seed.p[j]) < 0.25 * span[j];
            // Card 77L: 20 * tol only once the trace has gone much further than that. In a small model in metres (a hinge's
            // bore, 10 mm) the first five steps together were shorter than 20 * tol: the trace was taken for a loop there,
            // and the curve came out as a point.
            if (sameSide && gap < std::max(std::min(20 * tol, 0.1 * travelled), 0.2 * step.Length()) && T * startDir > 0) {
                if (t < 1 && out.pts.size() > 1) {  // overshot: end exactly back at the start instead
                    out.pts.back() = start;
                    out.qs.back() = seed;
                }
                out.closed = true;
                return;
            }
        }
        // A safety net: no curve on these faces is longer than this.
        if (travelled > maxLength) return;
    }
}

// ---------------------------------------------------------------- curves through points

std::vector<double> basisFns(const std::vector<double>& U, int p, double t)
{
    std::vector<double> N(U.size() - 1, 0.0);
    int last = -1;
    for (int i = 0; i + 1 < int(U.size()); ++i)
        if (U[size_t(i)] < U[size_t(i + 1)]) last = i;
    for (int i = 0; i + 1 < int(U.size()); ++i)
        N[size_t(i)] = (U[size_t(i)] <= t && t < U[size_t(i + 1)]) || (i == last && t == U[size_t(i + 1)]) ? 1.0 : 0.0;
    for (int d = 1; d <= p; ++d)
        for (int i = 0; i + d + 1 < int(U.size()); ++i) {
            double a = 0, b = 0;
            if (U[size_t(i + d)] > U[size_t(i)]) a = (t - U[size_t(i)]) / (U[size_t(i + d)] - U[size_t(i)]) * N[size_t(i)];
            if (U[size_t(i + d + 1)] > U[size_t(i + 1)])
                b = (U[size_t(i + d + 1)] - t) / (U[size_t(i + d + 1)] - U[size_t(i + 1)]) * N[size_t(i + 1)];
            N[size_t(i)] = a + b;
        }
    N.resize(U.size() - size_t(p) - 1);
    return N;
}

bool solveDense(std::vector<std::vector<double>> A, std::vector<ON_3dPoint>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-14) return false;
        std::swap(A[c], A[piv]);
        std::swap(B[c], B[piv]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c || A[r][c] == 0) continue;
            const double f = A[r][c] / A[c][c];
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            B[r] = B[r] - f * B[c];
        }
    }
    for (size_t r = 0; r < n; ++r) B[r] = B[r] / A[r][r];
    return true;
}

}  // namespace

std::unique_ptr<ON_Curve> curveThrough(const std::vector<ON_3dPoint>& pts, bool closed)
{
    const size_t K = pts.size();
    if (K < 2) return nullptr;
    // On one straight line: a line.
    {
        ON_3dVector d = pts.back() - pts.front();
        const double len = d.Length();
        bool straight = !closed && len > 0;
        if (straight) {
            d /= len;
            for (const ON_3dPoint& p : pts)
                if (((p - pts.front()) - ((p - pts.front()) * d) * d).Length() > 1e-9 * (1 + len)) {
                    straight = false;
                    break;
                }
        }
        if (straight) return std::make_unique<ON_LineCurve>(pts.front(), pts.back());
    }
    if (closed && K >= 3) {
        // A loop: through the points and back to the first (spacing taken from the points themselves).
        std::vector<ON_3dPoint> loop = pts;
        loop.push_back(pts.front());
        return curveThrough(loop, false);
    }
    const int q = int(std::min<size_t>(3, K - 1));
    std::vector<double> t(K, 0.0);
    for (size_t k = 1; k < K; ++k) t[k] = t[k - 1] + std::sqrt(pts[k].DistanceTo(pts[k - 1]));  // centripetal
    if (t[K - 1] <= 0) return nullptr;
    for (double& x : t) x /= t[K - 1];
    std::vector<double> U(size_t(q + 1), 0.0);
    for (size_t j = 1; j + size_t(q) < K; ++j) {
        double s = 0;
        for (size_t i = j; i < j + size_t(q); ++i) s += t[i];
        U.push_back(s / q);
    }
    for (int i = 0; i <= q; ++i) U.push_back(1.0);
    std::vector<std::vector<double>> A(K);
    for (size_t k = 0; k < K; ++k) A[k] = basisFns(U, q, t[k]);
    std::vector<ON_3dPoint> C = pts;
    if (!solveDense(A, C)) return nullptr;
    auto c = std::make_unique<ON_NurbsCurve>(3, false, q + 1, int(K));
    for (int i = 0; i < int(K); ++i) c->SetCV(i, C[size_t(i)]);
    for (size_t j = 1; j + 1 < U.size(); ++j) c->m_knot[j - 1] = U[j];
    return c;
}

namespace {

// The surface point nearest p, by Newton from (u, v) (moved there, kept in the domain).
void projectNear(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        s.Ev1Der(u, v, q, su, sv);
        const ON_3dVector r = q - p;
        const double a = su * su, b = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv);
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        const double nu = std::clamp(u + (e * c - b * f) / det, du.Min(), du.Max());
        const double nv = std::clamp(v + (a * f - b * e) / det, dv.Min(), dv.Max());
        if (std::abs(nu - u) + std::abs(nv - v) < 1e-15) break;
        u = nu;
        v = nv;
    }
}

// Distance from p to a face's surface, by Newton from (u, v).
double distanceNear(const ON_Surface& s, const ON_3dPoint& p, double u, double v)
{
    projectNear(s, p, u, v);
    return s.PointAt(u, v).DistanceTo(p);
}

// The direction in a surface's (u, v) that moves its point along `t` (least squares).
ON_2dVector uvAlong(const ON_Surface& s, double u, double v, const ON_3dVector& t)
{
    ON_3dPoint p;
    ON_3dVector su, sv;
    s.Ev1Der(u, v, p, su, sv);
    double M[2][2] = {{su * su, su * sv}, {su * sv, sv * sv}}, r[2] = {su * t, sv * t};
    if (!solveN<2>(M, r)) return ON_2dVector(0, 0);
    return ON_2dVector(r[0], r[1]);
}

// Cubic Bezier pieces through points with given derivatives (per unit of the pieces' lengths L),
// joined into one NURBS curve whose parameter runs over the sum of the lengths.
template <class Pt, class Vec>
std::unique_ptr<ON_NurbsCurve> bezierChain(const std::vector<Pt>& P, const std::vector<Vec>& D, const std::vector<double>& L,
                                            int dim)
{
    const int n = int(P.size()) - 1;
    auto c = std::make_unique<ON_NurbsCurve>(dim, false, 4, 3 * n + 1);
    auto cv = [&](int i, const Pt& p) {
        if constexpr (std::is_same_v<Pt, ON_3dPoint>) {
            c->SetCV(i, p);
        } else {
            const double x[2] = {p.x, p.y};
            c->SetCV(i, ON::intrinsic_point_style, x);
        }
    };
    double t = 0;
    int kn = 0;
    for (int r = 0; r < 3; ++r) c->m_knot[kn++] = 0;
    for (int k = 0; k < n; ++k) {
        const double l = L[size_t(k)];
        cv(3 * k, P[size_t(k)]);
        cv(3 * k + 1, P[size_t(k)] + (l / 3) * D[size_t(k)]);
        cv(3 * k + 2, P[size_t(k) + 1] - (l / 3) * D[size_t(k) + 1]);
        t += std::max(l, 1e-12);
        for (int r = 0; r < 3; ++r) c->m_knot[kn++] = t;
    }
    cv(3 * n, P.back());
    return c;
}

// A traced curve, fitted: in space, and in each face's (u, v) (all three with the same pieces).
struct Fit {
    std::unique_ptr<ON_Curve> curve, uvA, uvB;
};

// A curve through a trace: cubic pieces between neighbouring points, each leaving and arriving along
// the direction both surfaces share there (so the curve follows them closely and smoothly), and the
// same pieces in each face's (u, v), so the parameter curves (trims) land on the space curve. A piece
// that strays more than half of tol somewhere gets the true point half way added.
Fit fitTrace(const Face& A, const Face& B, Trace tr, double tol)
{
    std::vector<ON_3dPoint> P = tr.pts;
    std::vector<Q> qs = tr.qs;
    const bool closed = tr.closed && P.size() >= 3;
    if (closed && P.front().DistanceTo(P.back()) > tol) {
        P.push_back(P.front());
        qs.push_back(qs.front());
    } else if (closed) {
        P.back() = P.front();
        qs.back() = qs.front();
    }
    // Card 77S: an end moved back onto the edge it left by (snapToEdge) may lie behind the point before it: the curve then
    // doubled back there, its end tangent looked the wrong way, and the face it cut could not be divided (the ground cut
    // of a cluster of billowing volumes came out or not with the last digits: in millimetres, not in metres). A trace
    // turns a few degrees a step, so a turn past a right angle next to an end is such a point: left out.
    if (!closed) {
        const auto folded = [](const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { return (b - a) * (c - b) <= 0; };
        while (P.size() > 2 && folded(P[0], P[1], P[2])) P.erase(P.begin() + 1), qs.erase(qs.begin() + 1);
        while (P.size() > 2 && folded(P[P.size() - 3], P[P.size() - 2], P[P.size() - 1])) P.erase(P.end() - 2), qs.erase(qs.end() - 2);
    }
    const size_t n0 = P.size();
    std::vector<ON_3dVector> T(n0);
    for (size_t k = 0; k < n0; ++k) {
        ON_3dVector t = along(evaluate(A, B, qs[k]));
        const ON_3dVector chord = (k + 1 < n0 ? P[k + 1] : (closed ? P[1] : P[k])) - (k > 0 ? P[k - 1] : (closed ? P[n0 - 2] : P[k]));
        if (t.IsZero()) {
            t = chord;
            t.Unitize();
        } else if (t * chord < 0) {
            t = -t;
        }
        T[k] = t;
    }
    if (closed) T.back() = T.front();
    auto uvA = [&](const Q& q) { return ON_2dPoint(q.p[0], q.p[1]); };
    auto uvB = [&](const Q& q) { return ON_2dPoint(q.p[2], q.p[3]); };
    auto dA = [&](size_t k) { return uvAlong(*A.s, qs[k].p[0], qs[k].p[1], T[k]); };
    auto dB = [&](size_t k) { return uvAlong(*B.s, qs[k].p[2], qs[k].p[3], T[k]); };
    auto h00 = [](double s) { return 2 * s * s * s - 3 * s * s + 1; };
    auto h10 = [](double s) { return s * s * s - 2 * s * s + s; };
    auto h01 = [](double s) { return -2 * s * s * s + 3 * s * s; };
    auto h11 = [](double s) { return s * s * s - s * s; };
    auto lerp = [](const Q& a, const Q& b, double s) {
        Q m;
        for (int i = 0; i < 4; ++i) m.p[i] = (1 - s) * a.p[i] + s * b.p[i];
        return m;
    };
    // How far the piece from point i to point j strays: the space curve from both surfaces, and each
    // parameter curve's point on its surface from the space curve.
    auto stray = [&](size_t i, size_t j, std::initializer_list<double> at) {
        const double L = P[i].DistanceTo(P[j]);
        const ON_2dVector ai = dA(i), aj = dA(j), bi = dB(i), bj = dB(j);
        double worst = 0;
        for (double s : at) {
            const ON_3dPoint h = h00(s) * P[i] + h10(s) * L * T[i] + h01(s) * P[j] + h11(s) * L * T[j];
            const ON_2dPoint ua = h00(s) * uvA(qs[i]) + h10(s) * L * ai + h01(s) * uvA(qs[j]) + h11(s) * L * aj;
            const ON_2dPoint ub = h00(s) * uvB(qs[i]) + h10(s) * L * bi + h01(s) * uvB(qs[j]) + h11(s) * L * bj;
            const Q g = lerp(qs[i], qs[j], s);
            worst = std::max({worst, distanceNear(*A.s, h, g.p[0], g.p[1]), distanceNear(*B.s, h, g.p[2], g.p[3]),
                              A.s->PointAt(ua.x, ua.y).DistanceTo(h), B.s->PointAt(ub.x, ub.y).DistanceTo(h)});
        }
        return worst;
    };
    // Card NODEGAP (8-6, a plane through a heavy lofted form): where a parameter curve cannot follow its surface within
    // tol (near a squeezed edge of the face) halving a piece did not bring it closer, every round doubled the points
    // there, and the fit ran to the node's time limit (one piece of 78 points: past 60 s). A piece is halved only while
    // halving helps (its halves stray less than three quarters of it); a piece within tol is not looked at again.
    // Enough points for any curve stop the refining too.
    std::vector<double> was(P.size() > 0 ? P.size() - 1 : 0, ON_DBL_MAX);  // per piece: what its parent strayed (0: done)
    const size_t most = std::max<size_t>(4000, 8 * P.size());
    for (int round = 0; round < 30 && P.size() < most; ++round) {
        if (interrupted()) break;  // card 61A
        bool refined = false;
        std::vector<ON_3dPoint> nP{P[0]};
        std::vector<Q> nq{qs[0]};
        std::vector<ON_3dVector> nT{T[0]};
        std::vector<double> nWas;
        for (size_t k = 0; k + 1 < P.size(); ++k) {
            if ((k & 63) == 0 && interrupted()) return Fit{};  // card 61A: given up (the caller throws it away)
            const double L = P[k].DistanceTo(P[k + 1]);
            bool split = false;
            double st = 0;
            if (was[k] > 0) {
                st = stray(k, k + 1, {0.2, 0.4, 0.5, 0.6, 0.8});
                if (st > 0.5 * tol && L > 0.01 * tol && st < 0.75 * was[k]) {
                    ON_3dVector dir = P[k + 1] - P[k];
                    dir.Unitize();
                    Q m = lerp(qs[k], qs[k + 1], 0.5);
                    const ON_3dPoint mid = h00(0.5) * P[k] + h10(0.5) * L * T[k] + h01(0.5) * P[k + 1] + h11(0.5) * L * T[k + 1];
                    if (settleOnPlane(A, B, m, mid, dir)) {
                        nP.push_back(evaluate(A, B, m).a);
                        nq.push_back(m);
                        ON_3dVector t = along(evaluate(A, B, m));
                        if (t.IsZero()) t = dir;
                        if (t * dir < 0) t = -t;
                        nT.push_back(t);
                        nWas.push_back(st);
                        nWas.push_back(st);
                        refined = split = true;
                    }
                }
            }
            if (!split) nWas.push_back(0);  // within tol, or no better for halving: left as it is
            nP.push_back(P[k + 1]);
            nq.push_back(qs[k + 1]);
            nT.push_back(T[k + 1]);
        }
        P = std::move(nP);
        qs = std::move(nq);
        T = std::move(nT);
        was = std::move(nWas);
        if (!refined) break;
    }
    // Fewer pieces where the curve is gentle: leave out a point when the piece over its two neighbours
    // stays within tol (every other point at most per pass, so the check always sees the true points).
    for (int pass = 0; pass < 12 && P.size() > 2; ++pass) {
        std::vector<size_t> keep{0};
        for (size_t i = 1; i + 1 < P.size(); ++i) {
            if ((i & 63) == 0 && interrupted()) return Fit{};  // card 61A
            const bool justDropped = keep.back() != i - 1;
            if (!justDropped && stray(i - 1, i + 1, {0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 0.875}) <= 0.5 * tol) continue;
            keep.push_back(i);
        }
        keep.push_back(P.size() - 1);
        if (keep.size() == P.size()) break;
        std::vector<ON_3dPoint> nP;
        std::vector<Q> nq;
        std::vector<ON_3dVector> nT;
        for (size_t i : keep) nP.push_back(P[i]), nq.push_back(qs[i]), nT.push_back(T[i]);
        P = std::move(nP);
        qs = std::move(nq);
        T = std::move(nT);
    }
    Fit out;
    if (P.size() < 2) return out;
    std::vector<double> L(P.size() - 1);
    for (size_t k = 0; k + 1 < P.size(); ++k) L[k] = P[k].DistanceTo(P[k + 1]);
    std::vector<ON_2dPoint> pa, pb;
    std::vector<ON_2dVector> da, db;
    for (size_t k = 0; k < P.size(); ++k) {
        pa.push_back(uvA(qs[k]));
        pb.push_back(uvB(qs[k]));
        da.push_back(dA(k));
        db.push_back(dB(k));
    }
    // Straight in space (plane meets plane, or a ruling): a line; its trims keep the cubic pieces.
    bool straight = !closed;
    const ON_Line chord(P.front(), P.back());
    for (const ON_3dPoint& p : P) straight = straight && chord.DistanceTo(p) <= 1e-9 * (1 + chord.Length());
    for (const ON_3dVector& t : T) straight = straight && ON_CrossProduct(t, chord.Direction()).Length() <= 1e-9 * (1 + chord.Length());
    if (straight && chord.Length() > 0) out.curve = std::make_unique<ON_LineCurve>(chord);
    else out.curve = bezierChain(P, T, L, 3);
    out.uvA = bezierChain(pa, da, L, 2);
    out.uvB = bezierChain(pb, db, L, 2);
    return out;
}

double distanceToTrace(const ON_3dPoint& p, const Trace& tr)
{
    double best = 1e300;
    for (size_t i = 0; i + 1 < tr.pts.size(); ++i) {
        const ON_Line l(tr.pts[i], tr.pts[i + 1]);
        double t = 0;
        l.ClosestPointTo(p, &t);
        best = std::min(best, p.DistanceTo(l.PointAt(std::clamp(t, 0.0, 1.0))));
    }
    if (tr.pts.size() == 1) best = p.DistanceTo(tr.pts[0]);
    return best;
}

bool boxesMeet(ON_BoundingBox a, const ON_BoundingBox& b) { return a.Intersection(b); }

// Small patches of a face with their boxes, for finding where faces may meet.
struct Patch {
    double u0, u1, v0, v1;
    ON_BoundingBox box;
};

std::vector<Patch> patches(const Face& f, int n)
{
    std::vector<Patch> out;
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j) {
            Patch p{f.du.ParameterAt(double(i) / n), f.du.ParameterAt(double(i + 1) / n), f.dv.ParameterAt(double(j) / n),
                    f.dv.ParameterAt(double(j + 1) / n), ON_BoundingBox()};
            for (int a = 0; a <= 4; ++a)
                for (int b = 0; b <= 4; ++b)
                    p.box.Set(f.s->PointAt(p.u0 + (p.u1 - p.u0) * a / 4, p.v0 + (p.v1 - p.v0) * b / 4), true);
            // Room for the surface bulging between the samples.
            const double pad = 0.15 * p.box.Diagonal().Length() + 1e-9;
            p.box.m_min -= ON_3dVector(pad, pad, pad);
            p.box.m_max += ON_3dVector(pad, pad, pad);
            out.push_back(p);
        }
    return out;
}

bool singularAt(const ON_3dVector& du, const ON_3dVector& dv)
{
    return ON_CrossProduct(du, dv).Length() <= 1e-8 * (du.Length() + dv.Length()) * (du.Length() + dv.Length());
}

bool samePlane(const Face& A, const Face& B, double tol)
{
    ON_Plane pa, pb;
    if (!A.s->IsPlanar(&pa, tol) || !B.s->IsPlanar(&pb, tol)) return false;
    return ON_CrossProduct(pa.zaxis, pb.zaxis).Length() < 1e-9 && std::abs(pa.DistanceTo(pb.origin)) <= tol;
}

// Seeds where the boundary of `F` (its domain's sides, or its trims) crosses the surface `G`: every curve that
// does not close on itself starts and ends on a boundary, so even a small piece across a corner is found.
// `swapped`: F is the second face of the pair (the seeds' parameters are put back in A, B order).
std::vector<Q> boundarySeeds(const Face& F, const Face& G, double hmax, bool swapped)
{
    // The boundary as (u, v) polylines.
    // A closed surface's seam is not a boundary (curves run across it), nor is a side shrunk to a pole.
    const bool closedU = F.s->IsClosed(0), closedV = F.s->IsClosed(1);
    std::vector<std::vector<ON_2dPoint>> rings;
    if (F.trimmed) {
        if (closedU || closedV) return {};  // its trims include the seam: leave it to the other seeds
        rings = F.loops;
    } else {
        const int n = 200;
        auto addSide = [&](int side, bool skip) {
            if (skip || F.s->IsSingular(side)) return;
            std::vector<ON_2dPoint> r;  // sides: 0 south (v min), 1 east (u max), 2 north (v max), 3 west (u min)
            for (int i = 0; i <= n; ++i) {
                const double t = double(i) / n;
                if (side == 0) r.push_back(ON_2dPoint(F.du.ParameterAt(t), F.dv.Min()));
                if (side == 1) r.push_back(ON_2dPoint(F.du.Max(), F.dv.ParameterAt(t)));
                if (side == 2) r.push_back(ON_2dPoint(F.du.ParameterAt(1 - t), F.dv.Max()));
                if (side == 3) r.push_back(ON_2dPoint(F.du.Min(), F.dv.ParameterAt(1 - t)));
            }
            rings.push_back(std::move(r));
        };
        addSide(0, closedV);
        addSide(1, closedU);
        addSide(2, closedV);
        addSide(3, closedU);
    }
    // Card 77L: a long straight trim (two points) was looked at at its ends only. Passing by a thin cylinder, the nearest
    // point of G from one end is no start for the other's (it came out on the far side, or the line went in and out
    // between them), and the crossing was lost: a hinge's bore left the parts' strips between two knuckles uncut. No
    // piece longer than a quarter of G's thinnest side now. Card 77S: nor than hmax: a point farther than that from G is
    // not looked at, so a straight edge from 2 m below a cutting plane to 2 m above it gave no crossing, and a short
    // piece of the section (0.8 m of a 25 m face) was lost.
    if (F.trimmed) {
        const ON_3dVector gd = G.box.Diagonal();
        double thin = ON_DBL_MAX;
        for (int i = 0; i < 3; ++i)
            if (gd[i] > 1e-3 * gd.Length()) thin = std::min(thin, gd[i]);
        for (auto& r : rings) {
            std::vector<ON_2dPoint> fine;
            for (size_t i = 0; i < r.size(); ++i) {  // each point with the pieces up to it from the one before
                const ON_2dPoint a = r[(i + r.size() - 1) % r.size()], b = r[i];
                const double len = F.s->PointAt(a.x, a.y).DistanceTo(F.s->PointAt(b.x, b.y));
                const int n = std::clamp(int(std::ceil(len / std::min(0.25 * thin, hmax))), 1, 64);
                for (int k = 1; k < n; ++k) fine.push_back(ON_2dPoint(a.x + (b.x - a.x) * k / n, a.y + (b.y - a.y) * k / n));
                fine.push_back(b);
            }
            r = std::move(fine);
        }
    }
    // A coarse grid of G to start each projection from.
    struct GP {
        double u, v;
        ON_3dPoint p;
    };
    std::vector<GP> grid;
    for (int i = 0; i <= 16; ++i)
        for (int j = 0; j <= 16; ++j) {
            const double u = G.du.ParameterAt(i / 16.0), v = G.dv.ParameterAt(j / 16.0);
            grid.push_back({u, v, G.s->PointAt(u, v)});
        }
    // Signed distance from F's boundary point to G (along G's normal there), with G's (u, v).
    struct Side {
        bool ok = false;
        double d = 0, u = 0, v = 0;
    };
    double gu = grid[0].u, gv = grid[0].v;
    const bool gClosedU = G.s->IsClosed(0), gClosedV = G.s->IsClosed(1);
    bool warm = false;
    auto side = [&](const ON_2dPoint& uv) {
        Side out;
        const ON_3dPoint p = F.s->PointAt(uv.x, uv.y);
        if (!warm) {
            double best = ON_DBL_MAX;
            for (const GP& g : grid)
                if (const double d = g.p.DistanceTo(p); d < best) best = d, gu = g.u, gv = g.v;
        }
        projectNear(*G.s, p, gu, gv);
        // Card 77L: stopped at a closed surface's seam, the nearest point may be just across it: tried from there too.
        for (int dir = 0; dir < 2; ++dir) {
            if (!(dir == 0 ? gClosedU : gClosedV)) continue;
            const ON_Interval& d = dir == 0 ? G.du : G.dv;
            const double at = dir == 0 ? gu : gv, eps = 1e-9 * d.Length();
            if (at > d.Min() + eps && at < d.Max() - eps) continue;
            double u2 = gu, v2 = gv;
            (dir == 0 ? u2 : v2) = at > d.Mid() ? d.Min() : d.Max();
            projectNear(*G.s, p, u2, v2);
            if (G.s->PointAt(u2, v2).DistanceTo(p) < G.s->PointAt(gu, gv).DistanceTo(p)) gu = u2, gv = v2;
        }
        ON_3dPoint q;
        ON_3dVector su, sv;
        G.s->Ev1Der(gu, gv, q, su, sv);
        ON_3dVector n = ON_CrossProduct(su, sv);
        if (!n.Unitize() || p.DistanceTo(q) > hmax) {
            warm = false;
            return out;
        }
        warm = true;  // the next boundary point starts from here
        out.ok = valid(G, gu, gv);
        out.d = (p - q) * n;
        out.u = gu;
        out.v = gv;
        return out;
    };
    std::vector<Q> seeds;
    const double noise = 1e-12 * std::max(F.box.m_max.MaximumCoordinate(), F.box.m_min.MaximumCoordinate());
    for (const auto& ring : rings) {
        warm = false;
        // Trim loops close on themselves; the domain's sides are open runs.
        const bool loop = F.trimmed;
        Side prev = side(loop ? ring.back() : ring.front());
        ON_2dPoint prevUV = loop ? ring.back() : ring.front();
        for (const ON_2dPoint& uv : ring) {
            const Side cur = side(uv);
            // Card 77L: a side lying in G (a wall's top in the eaves' plane): its pieces' distances are rounding only, no
            // crossings.
            const bool lies = F.trimmed && std::abs(prev.d) < noise && std::abs(cur.d) < noise;
            if (prev.ok && cur.ok && !lies && (prev.d > 0) != (cur.d > 0)) {
                // The crossing, found exactly along the boundary (bisection), so the seed is on both.
                double lo = 0, hi = 1;
                Side at = prev;
                ON_2dPoint f = prevUV;
                for (int it = 0; it < 50; ++it) {
                    const double m = 0.5 * (lo + hi);
                    const ON_2dPoint mid(prevUV.x + m * (uv.x - prevUV.x), prevUV.y + m * (uv.y - prevUV.y));
                    gu = (at.ok ? at.u : gu), gv = (at.ok ? at.v : gv);
                    warm = true;
                    const Side sm = side(mid);
                    if (!sm.ok) break;
                    at = sm;
                    f = mid;
                    if ((sm.d > 0) == (prev.d > 0)) lo = m;
                    else hi = m;
                }
                seeds.push_back(swapped ? Q{{at.u, at.v, f.x, f.y}} : Q{{f.x, f.y, at.u, at.v}});
                gu = cur.u, gv = cur.v;  // carry on from the next sample
            }
            prev = cur;
            prevUV = uv;
        }
    }
    return seeds;
}

// Seeds for small closed loops where the face F meets a plane: every such loop goes round a highest or
// lowest point of F measured along the plane's normal. Those points are found (where the slope along the
// normal is zero and the surface curves the same way both ways), and from each, the first point outwards
// that lies on the plane is a seed. `swapped`: F is the second face of the pair.
std::vector<Q> extremumSeeds(const Face& F, const Face& P, const ON_Plane& plane, bool swapped)
{
    const ON_3dVector n = plane.zaxis;
    const double level = n * ON_3dVector(plane.origin);
    auto f = [&](double u, double v) { return n * ON_3dVector(F.s->PointAt(u, v)); };
    std::vector<ON_2dPoint> extrema;
    const int G = 20;
    for (int i = 0; i < G; ++i)
        for (int j = 0; j < G; ++j) {
            double u = F.du.ParameterAt((i + 0.5) / G), v = F.dv.ParameterAt((j + 0.5) / G);
            bool ok = false;
            for (int it = 0; it < 30; ++it) {
                ON_3dPoint p;
                ON_3dVector su, sv, suu, suv, svv;
                if (!F.s->Ev2Der(u, v, p, su, sv, suu, suv, svv)) break;
                const double gu = n * su, gv = n * sv, huu = n * suu, huv = n * suv, hvv = n * svv;
                const double det = huu * hvv - huv * huv;
                if (std::abs(det) < 1e-300) break;
                const double du = (hvv * gu - huv * gv) / det, dv = (huu * gv - huv * gu) / det;
                u -= du;
                v -= dv;
                if (!F.du.Includes(u) || !F.dv.Includes(v)) break;
                if (std::abs(du) + std::abs(dv) < 1e-12 * (F.du.Length() + F.dv.Length())) {
                    ok = det > 0;  // a highest or lowest point, not a saddle
                    break;
                }
            }
            if (!ok || !valid(F, u, v)) continue;
            bool seen = false;
            for (const ON_2dPoint& e : extrema)
                seen = seen || (std::abs(e.x - u) < 1e-6 * F.du.Length() && std::abs(e.y - v) < 1e-6 * F.dv.Length());
            if (!seen) extrema.push_back(ON_2dPoint(u, v));
        }
    std::vector<Q> seeds;
    for (const ON_2dPoint& e : extrema) {
        const double fe = f(e.x, e.y) - level;
        if (std::abs(fe) < 1e-12) continue;
        // Outwards in a few directions to the first point on the plane.
        for (int k = 0; k < 8; ++k) {
            const double a = k * ON_PI / 4, cu = std::cos(a) * F.du.Length(), cv = std::sin(a) * F.dv.Length();
            double lo = 0, hi = 0;
            bool found = false;
            for (int step = 1; step <= 400 && !found; ++step) {
                const double t = step / 400.0;
                const double u = e.x + t * cu, v = e.y + t * cv;
                if (!F.du.Includes(u) || !F.dv.Includes(v)) break;
                if ((f(u, v) - level > 0) != (fe > 0)) {
                    lo = (step - 1) / 400.0;
                    hi = t;
                    found = true;
                }
            }
            if (!found) continue;
            for (int it = 0; it < 50; ++it) {
                const double m = 0.5 * (lo + hi);
                if ((f(e.x + m * cu, e.y + m * cv) - level > 0) == (fe > 0)) lo = m;
                else hi = m;
            }
            const double u = e.x + lo * cu, v = e.y + lo * cv;
            double pu = P.du.Mid(), pv = P.dv.Mid();
            projectNear(*P.s, F.s->PointAt(u, v), pu, pv);
            seeds.push_back(swapped ? Q{{pu, pv, u, v}} : Q{{u, v, pu, pv}});
            break;  // one seed per loop is enough
        }
    }
    return seeds;
}

// The nearest parameters of a flat face's surface to a point of it (Newton from the middle, else from a grid).
bool parametersAt(const Face& F, const ON_3dPoint& p, double& u, double& v, double tol)
{
    for (int n : {1, 4})
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < n; ++j) {
                u = F.du.ParameterAt((i + 0.5) / n), v = F.dv.ParameterAt((j + 0.5) / n);
                projectNear(*F.s, p, u, v);
                if (F.s->PointAt(u, v).DistanceTo(p) <= tol) return true;
            }
    return false;
}

thread_local bool t_workedOut = false;  // WorkedOutCrossings

// Two flat faces with straight edges: where they cross is worked out, not traced (the planes' line, the stretches of it
// inside both outlines). Traced, a long crossing at a grazing angle could stop short or come in pieces, and solids of flat
// faces (a building's leaning blades) could not be joined. False: not such faces, or a corner lies on the other's plane
// (an edge may then run along it), which is left to the tracing.
bool flatCrossing(const Face& A, const Face& B, double tol, std::vector<Trace>& traces)
{
    const double fine = 0.01 * tol;
    ON_Plane pl[2];
    const Face* F[2] = {&A, &B};
    for (int k = 0; k < 2; ++k) {
        if (!F[k]->s->IsPlanar(&pl[k], fine) || F[k]->edges.size() < 3) return false;
        for (const ON_Curve* e : F[k]->edges)
            if (!e->IsLinear(fine)) return false;
    }
    ON_3dVector d = ON_CrossProduct(pl[0].zaxis, pl[1].zaxis);
    if (d.Length() < 1e-4 || !d.Unitize()) return false;
    std::vector<std::pair<double, ON_3dPoint>> at[2];  // where each outline crosses the other's plane, along the line
    for (int k = 0; k < 2; ++k) {
        const ON_Plane& other = pl[1 - k];
        for (const ON_Curve* e : F[k]->edges) {
            const ON_3dPoint p = e->PointAtStart(), q = e->PointAtEnd();
            const double hp = (p - other.origin) * other.zaxis, hq = (q - other.origin) * other.zaxis;
            if (std::abs(hp) <= 2 * tol || std::abs(hq) <= 2 * tol) return false;
            if ((hp > 0) == (hq > 0)) continue;
            const ON_3dPoint x = p + (hp / (hp - hq)) * (q - p);
            at[k].push_back({(x - pl[0].origin) * d, x});
        }
        if (at[k].size() % 2) return false;
        std::sort(at[k].begin(), at[k].end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    }
    std::vector<Trace> made;
    for (size_t i = 0; i + 1 < at[0].size(); i += 2)
        for (size_t j = 0; j + 1 < at[1].size(); j += 2) {
            const auto& from = at[0][i].first > at[1][j].first ? at[0][i] : at[1][j];
            const auto& to = at[0][i + 1].first < at[1][j + 1].first ? at[0][i + 1] : at[1][j + 1];
            if (to.first - from.first <= fine) continue;
            Trace t;
            for (const ON_3dPoint& x : {from.second, to.second}) {
                Q q;
                if (!parametersAt(A, x, q.p[0], q.p[1], 0.1 * tol) || !parametersAt(B, x, q.p[2], q.p[3], 0.1 * tol)) return false;
                t.pts.push_back(x), t.qs.push_back(q);
            }
            made.push_back(std::move(t));
        }
    traces = std::move(made);
    return true;
}

void intersectFaces(const Face& A, const Face& B, double tol, std::vector<FaceCut>& out, bool& tangent)
{
    ON_BoundingBox ba = A.box;
    ba.m_min -= ON_3dVector(tol, tol, tol);
    ba.m_max += ON_3dVector(tol, tol, tol);
    if (!ba.Intersection(B.box)) return;
    if (samePlane(A, B, tol)) return;  // an overlap of two faces is not a curve
    const double hmax = 0.05 * std::min(A.box.Diagonal().Length(), B.box.Diagonal().Length()) + 10 * tol;
    std::vector<Trace> traces;
    if (t_workedOut && flatCrossing(A, B, tol, traces)) {
        for (const Trace& t : traces) {
            Fit f = fitTrace(A, B, t, tol);
            if (!f.curve) continue;
            FaceCut cut;
            cut.faceA = A.index, cut.faceB = B.index;
            cut.curve = std::move(f.curve), cut.uvA = std::move(f.uvA), cut.uvB = std::move(f.uvB);
            out.push_back(std::move(cut));
        }
        return;
    }
    // Already traced: near a trace in space *and* in both surfaces' parameters (across a closed
    // surface's seam a point can be close in space yet on a piece not traced yet).
    const double span[4] = {A.du.Length(), A.dv.Length(), B.du.Length(), B.dv.Length()};
    // `reach`: 0.6 hmax for a seed (no need to trace from near a traced part). Card NODEGAP2 (wd-4, seeds 4, 6, 8, 14
    // ...): a point of a new trace is old only much closer. Near a cut grazing a cap's rim the curve comes back within
    // 0.6 hmax of itself (its two ends on the side face, a short chord across the cap apart), and the new trace's part
    // near the second end was taken for the first end's and left out: the section stayed open. A trace's points are on
    // the curve, and its steps bend less than 5 degrees, so a point on a traced part is within about a hundredth of a
    // step of its chord: a twentieth of the longest step is plenty.
    const double runReach = std::max(0.05 * hmax, 20 * tol);
    auto known = [&](const ON_3dPoint& p, const Q& q, double reach) {
        for (const Trace& t : traces)
            for (size_t i = 0; i < t.pts.size(); ++i) {
                const ON_3dPoint& a = t.pts[i];
                const ON_3dPoint& b = t.pts[std::min(i + 1, t.pts.size() - 1)];
                double s = 0;
                ON_Line(a, b).ClosestPointTo(p, &s);
                if (p.DistanceTo(ON_Line(a, b).PointAt(std::clamp(s, 0.0, 1.0))) >= reach) continue;
                bool sameSide = true;
                for (int j = 0; j < 4; ++j) sameSide = sameSide && std::abs(q.p[j] - t.qs[i].p[j]) < 0.25 * span[j];
                if (sameSide) return true;
            }
        return false;
    };
    // Card 77S: a crossing of an edge a little way off the end of a trace, the faces left out between them (a notch 28 mm
    // across, its tip close by): another piece starts there.
    auto pastNotch = [&](const ON_3dPoint& p, const Q& q) {
        bool notch = false;
        for (const Trace& t : traces) {
            for (size_t i = 0; i + 1 < t.pts.size(); ++i)
                if (ON_Line(t.pts[i], t.pts[i + 1]).MinimumDistanceTo(p) <= 2 * tol) return false;
            for (const ON_3dPoint& e : {t.pts.front(), t.pts.back()})
                if (!t.closed && e.DistanceTo(p) < runReach) notch = notch || notchBetween(A, B, q, p, e);
        }
        return notch;
    };
    const bool bothFlat = A.s->IsPlanar(nullptr, tol) && B.s->IsPlanar(nullptr, tol);
    const auto pa = patches(A, 8), pb = patches(B, 8);
    std::vector<Q> seeds = boundarySeeds(A, B, hmax, false);
    for (const Q& q : boundarySeeds(B, A, hmax, true)) seeds.push_back(q);
    // Card 77S: where the curve crosses an edge, found exactly: a trace ends there when it leaves the faces (march), and a
    // piece starting there is another one however near a traced one ends (a narrow notch between the two).
    std::vector<Q> stops;
    std::vector<ON_3dPoint> stopPts;
    for (Q& q : seeds) {
        Q c = q;
        if (!settle(A, B, c, tol)) continue;
        stops.push_back(c);
        stopPts.push_back(evaluate(A, B, c).a);
    }
    const size_t boundaryCount = seeds.size();
    {
        // One face flat (a cutting plane, say): small closed loops round the other's highs and lows.
        ON_Plane pl;
        if (B.s->IsPlanar(&pl, tol) && !A.s->IsPlanar(nullptr, tol))
            for (const Q& q : extremumSeeds(A, B, pl, false)) seeds.push_back(q);
        else if (A.s->IsPlanar(&pl, tol) && !B.s->IsPlanar(nullptr, tol))
            for (const Q& q : extremumSeeds(B, A, pl, true)) seeds.push_back(q);
    }
    for (const Patch& x : pa)
        for (const Patch& y : pb) {
            if (!boxesMeet(x.box, y.box)) continue;
            // Seeds: both patches' middles; and each middle with the nearest point of the other surface
            // (a large patch's middle can be far from a small piece of curve near the other's corner).
            const double ua = 0.5 * (x.u0 + x.u1), va = 0.5 * (x.v0 + x.v1), ub = 0.5 * (y.u0 + y.u1), vb = 0.5 * (y.v0 + y.v1);
            double pu = ub, pv = vb, qu = ua, qv = va;
            projectNear(*B.s, A.s->PointAt(ua, va), pu, pv);
            projectNear(*A.s, B.s->PointAt(ub, vb), qu, qv);
            seeds.push_back(Q{{ua, va, ub, vb}});
            seeds.push_back(Q{{ua, va, pu, pv}});
            seeds.push_back(Q{{qu, qv, ub, vb}});
        }
    // Card 37B (a_hard_05): a seed that settles on one face's border (a corner of a tower's bevel, every seed of a long
    // thin cutter's face ending there) is not on that face; the curve may still run on into both faces from there (a
    // 35 mm piece across the bevel). Seeds a little way along the curve from such a point, both ways, are tried too.
    std::vector<Q> nudged;
    std::vector<ON_3dPoint> nudgedFrom;
    auto nudge = [&](const Q& q) {
        const Eval e = evaluate(A, B, q);
        ON_3dVector d = ON_CrossProduct(ON_CrossProduct(e.au, e.av), ON_CrossProduct(e.bs, e.bt));
        if (!d.Unitize()) return;
        for (const ON_3dPoint& f : nudgedFrom)
            if (f.DistanceTo(e.a) < 10 * tol) return;
        nudgedFrom.push_back(e.a);
        for (double k : {1e-3, 1e-2, 1e-1})
            for (double sgn : {1.0, -1.0}) {
                Q n = q;
                if (settleOnPlane(A, B, n, e.a + sgn * k * hmax * d, d)) nudged.push_back(n);
            }
    };
    for (size_t si = 0; si < seeds.size() + nudged.size(); ++si) {
            if (interrupted()) return;  // card 61A: a time limit (the form executor's step) gives up here; no scope: never
            Q q = si < seeds.size() ? seeds[si] : nudged[si - seeds.size()];
            if (!settle(A, B, q, tol)) continue;
            const bool inA = valid(A, q.p[0], q.p[1]), inB = valid(B, q.p[2], q.p[3]);
            if (si < seeds.size() && inA != inB && nudgedFrom.size() < 8) nudge(q);
            if (!inA || !inB) continue;
            // On a pole (a sphere's tip, where the surface has no normal) the curve has no clear way
            // on; the seeds beside it trace it up to the pole.
            const Eval se = evaluate(A, B, q);
            if (singularAt(se.au, se.av) || singularAt(se.bs, se.bt)) continue;
            // Where the surfaces nearly touch (a saddle level of a cut, curves crossing) the way on is
            // unclear: leave it to the seeds beside it. Card 77S: not between two planes, whose line is plain at any angle:
            // the plane of a section met a roof sloping less than 3 degrees, and every seed was left.
            if (!bothFlat) {
                ON_3dVector na = ON_CrossProduct(se.au, se.av), nb = ON_CrossProduct(se.bs, se.bt);
                if (na.Unitize() && nb.Unitize() && ON_CrossProduct(na, nb).Length() < 0.05) continue;
            }
            const ON_3dPoint p = se.a;
            if (known(p, q, si < boundaryCount ? runReach : 0.6 * hmax) && !(si < boundaryCount && pastNotch(p, q))) continue;
            Trace fwd;
            march(A, B, q, 1, hmax, tol, fwd, true, stops, stopPts);
            if (fwd.tangent) {
                tangent = true;
                continue;
            }
            Trace back;
            if (!fwd.closed) {
                march(A, B, q, -1, hmax, tol, back, false, stops, stopPts);
                if (back.tangent) tangent = true;
                if (back.closed) {
                    // Round a loop the other way (the forward step stopped short): the loop is the backward
                    // part, from the seed.
                    back.pts.insert(back.pts.begin(), fwd.pts.front());
                    back.qs.insert(back.qs.begin(), fwd.qs.front());
                    std::reverse(back.pts.begin(), back.pts.end());
                    std::reverse(back.qs.begin(), back.qs.end());
                    fwd = std::move(back);
                    fwd.closed = true;
                    back = Trace{};
                }
            }
            if (!fwd.closed && !back.pts.empty()) {
                // The backward part, reversed, then the forward part.
                std::reverse(back.pts.begin(), back.pts.end());
                std::reverse(back.qs.begin(), back.qs.end());
                back.pts.insert(back.pts.end(), fwd.pts.begin(), fwd.pts.end());
                back.qs.insert(back.qs.end(), fwd.qs.begin(), fwd.qs.end());
                fwd.pts = std::move(back.pts);
                fwd.qs = std::move(back.qs);
            }
            // Where the new trace runs along one traced before, that part is the same curve again: keep
            // only the new runs (each with the point where it meets the old curve, so they join up).
            if (!traces.empty() && !fwd.closed) {
                // 2026-12-26 (card HARD, 13_free_loft_between_sections): a point past the END of a traced part is not
                // on it. A trace stops where the curve turns on a sudden (a surface's crease), and the next one comes up
                // to the same place from the other side; its last points, within runReach (0.035 here) of the first
                // one's end, were taken for traced and dropped, so the two pieces ended 0.036 apart and a level cut
                // round a creased loft came in four pieces that did not join ("The cut must run from edge to edge").
                // 1: on a traced part; 2: past a trace's end, within 2 tol of it (they meet there: that end is given);
                // 0: new.
                std::vector<int> old(fwd.pts.size());
                std::vector<ON_3dPoint> endP(fwd.pts.size());
                std::vector<Q> endQ(fwd.pts.size());
                for (size_t k = 0; k < fwd.pts.size(); ++k) {
                    const ON_3dPoint& p = fwd.pts[k];
                    int found = 0;
                    for (const Trace& t : traces) {
                        // The nearest place of this trace (of its part on the same side of a closed surface's seam).
                        const size_t n = t.pts.size();
                        double nearest = ON_DBL_MAX;
                        bool pastEnd = false;
                        size_t end = 0;
                        for (size_t i = 0; i + 1 < n; ++i) {
                            bool sameSide = true;
                            for (int j = 0; j < 4; ++j) sameSide = sameSide && std::abs(fwd.qs[k].p[j] - t.qs[i].p[j]) < 0.25 * span[j];
                            if (!sameSide) continue;
                            const ON_Line seg(t.pts[i], t.pts[i + 1]);
                            double s = 0;
                            if (!seg.ClosestPointTo(p, &s)) s = 0;
                            const double d = p.DistanceTo(seg.PointAt(std::clamp(s, 0.0, 1.0)));
                            if (d >= nearest) continue;
                            nearest = d;
                            const bool before = !t.closed && i == 0 && s < 0, after = !t.closed && i + 2 == n && s > 1;
                            pastEnd = before || after;
                            end = before ? 0 : n - 1;
                        }
                        if (pastEnd) {
                            if (!found && nearest <= 2 * tol) found = 2, endP[k] = t.pts[end], endQ[k] = t.qs[end];
                        } else if (nearest < runReach) {
                            found = 1;
                            break;
                        }
                    }
                    old[k] = found;
                }
                std::vector<Trace> runs;
                for (size_t i = 0; i < fwd.pts.size();) {
                    if (old[i]) {
                        ++i;
                        continue;
                    }
                    size_t j = i;
                    while (j < fwd.pts.size() && !old[j]) ++j;
                    const size_t lo = i > 0 ? i - 1 : i, hi = j < fwd.pts.size() ? j + 1 : j;
                    Trace r;
                    r.pts.assign(fwd.pts.begin() + long(lo), fwd.pts.begin() + long(hi));
                    r.qs.assign(fwd.qs.begin() + long(lo), fwd.qs.begin() + long(hi));
                    if (lo < i && old[lo] == 2) r.pts.front() = endP[lo], r.qs.front() = endQ[lo];
                    if (hi > j && old[j] == 2) r.pts.back() = endP[j], r.qs.back() = endQ[j];
                    if (r.pts.size() >= 2) runs.push_back(std::move(r));
                    i = j;
                }
                for (auto& r : runs) traces.push_back(std::move(r));
                continue;
            }
            if (fwd.pts.size() >= 2) traces.push_back(std::move(fwd));
    }
    const size_t first = out.size();
    for (Trace& t : traces) {
        if (interrupted()) return;  // card 61A
        // Drop near-duplicate neighbours (a boundary point can repeat the last step).
        Trace clean;
        clean.closed = t.closed;
        for (size_t i = 0; i < t.pts.size(); ++i)
            if (clean.pts.empty() || clean.pts.back().DistanceTo(t.pts[i]) > tol * 1e-2) {
                clean.pts.push_back(t.pts[i]);
                clean.qs.push_back(t.qs[i]);
            }
        if (clean.pts.size() < 2) continue;
        // Both ends onto the edge they stopped at (one end may be a seed found on a trim polygon).
        if (!clean.closed)
            for (size_t i : {size_t(0), clean.pts.size() - 1})
                if (snapToEdge(A, B, clean.qs[i], tol)) {
                    clampTo(A, B, clean.qs[i]);
                    clean.pts[i] = evaluate(A, B, clean.qs[i]).a;
                }
        Fit f = fitTrace(A, B, clean, tol);
        if (!f.curve) continue;
        // A curve along a closed surface's seam is traced from both sides of it (u at the start and at
        // the end of the domain): the same curve twice. Keep one.
        bool twice = false;
        for (size_t k = first; k < out.size() && !twice; ++k) {
            const ON_Curve& o = *out[k].curve;
            twice = true;
            for (int i = 0; i <= 8 && twice; ++i) {
                const ON_3dPoint p = f.curve->PointAt(f.curve->Domain().ParameterAt(i / 8.0));
                twice = p.DistanceTo(o.PointAt(closestParameter(o, p))) <= 10 * tol;
            }
        }
        if (twice) continue;
        FaceCut cut;
        cut.faceA = A.index;
        cut.faceB = B.index;
        cut.curve = std::move(f.curve);
        cut.uvA = std::move(f.uvA);
        cut.uvB = std::move(f.uvB);
        out.push_back(std::move(cut));
    }
}

}  // namespace

WorkedOutCrossings::WorkedOutCrossings(bool on) : m_was(t_workedOut) { t_workedOut = on; }
WorkedOutCrossings::~WorkedOutCrossings() { t_workedOut = m_was; }

BrepCuts cutsBetween(const ON_Brep& a, const ON_Brep& b, double tol)
{
    BrepCuts out;
    std::vector<Face> fa, fb;
    for (int i = 0; i < a.m_F.Count(); ++i) fa.push_back(makeFace(a, i, tol));
    for (int i = 0; i < b.m_F.Count(); ++i) fb.push_back(makeFace(b, i, tol));
    bool tangent = false;
    for (const Face& x : fa)
        for (const Face& y : fb) {
            if (interrupted()) return out;  // card 61A: the caller throws the result away
            intersectFaces(x, y, tol, out.cuts, tangent);
        }
    if (tangent) out.warning = "The surfaces touch tangentially somewhere; that part could not be traced reliably.";
    return out;
}

SurfaceHits intersectBreps(const ON_Brep& a, const ON_Brep& b, double tol)
{
    SurfaceHits out;
    BrepCuts cuts = cutsBetween(a, b, tol);
    out.warning = cuts.warning;
    // Pieces from neighbouring faces meet at the edges: join them.
    std::vector<const ON_Curve*> raw;
    for (const auto& c : cuts.cuts) raw.push_back(c.curve.get());
    JoinResult joined = joinCurves(raw, 10 * tol);
    std::vector<bool> used(raw.size(), false);
    for (const auto& u : joined.used)
        for (int i : u) used[size_t(i)] = true;
    for (auto& j : joined.curves) out.curves.push_back(std::move(j));
    for (size_t i = 0; i < raw.size(); ++i)
        if (!used[i]) out.curves.push_back(std::move(cuts.cuts[i].curve));
    // A loop that came back to its start across a closed surface's seam: closed.
    for (auto& c : out.curves)
        if (!c->IsClosed() && c->PointAtStart().DistanceTo(c->PointAtEnd()) <= 10 * tol) c->SetEndPoint(c->PointAtStart());
    return out;
}

std::vector<ON_3dPoint> intersectCurveBrep(const ON_Curve& c, const ON_Brep& b, double tol)
{
    std::vector<ON_3dPoint> out;
    for (int fi = 0; fi < b.m_F.Count(); ++fi) {
        const Face f = makeFace(b, fi, tol);
        const auto ps = patches(f, 8);
        const int n = 64 * std::max(1, c.SpanCount());
        for (int k = 0; k < n; ++k) {
            const double t0 = c.Domain().ParameterAt(double(k) / n), t1 = c.Domain().ParameterAt(double(k + 1) / n);
            ON_BoundingBox sb;
            sb.Set(c.PointAt(t0), false);
            sb.Set(c.PointAt(t1), true);
            sb.Set(c.PointAt(0.5 * (t0 + t1)), true);
            for (const Patch& p : ps) {
                if (!boxesMeet(sb, p.box)) continue;
                // Newton on C(t) = S(u, v).
                double t = 0.5 * (t0 + t1), u = 0.5 * (p.u0 + p.u1), v = 0.5 * (p.v0 + p.v1);
                bool ok = false;
                for (int it = 0; it < 40; ++it) {
                    ON_3dPoint cp, sp;
                    ON_3dVector ct, su, sv;
                    c.Ev1Der(t, cp, ct);
                    f.s->Ev1Der(u, v, sp, su, sv);
                    const ON_3dVector F = cp - sp;
                    if (F.Length() < 1e-11 * (1 + ON_3dVector(cp).Length())) {
                        ok = true;
                        break;
                    }
                    double M[3][3] = {{ct.x, -su.x, -sv.x}, {ct.y, -su.y, -sv.y}, {ct.z, -su.z, -sv.z}};
                    double r[3] = {-F.x, -F.y, -F.z};
                    if (!solveN<3>(M, r)) break;
                    t = std::clamp(t + r[0], c.Domain().Min(), c.Domain().Max());
                    u = std::clamp(u + r[1], f.du.Min(), f.du.Max());
                    v = std::clamp(v + r[2], f.dv.Min(), f.dv.Max());
                }
                if (!ok || !valid(f, u, v)) continue;
                const ON_3dPoint hit = c.PointAt(t);
                bool dup = false;
                for (const auto& h : out) dup = dup || h.DistanceTo(hit) < 10 * tol;
                if (!dup) out.push_back(hit);
            }
        }
    }
    return out;
}

}  // namespace dn
