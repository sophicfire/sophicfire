// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Sweep.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Loft.h"
#include "core/Rebuild.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

// A stretch of the rail with no corner in it.
struct Run {
    std::unique_ptr<ON_Curve> curve;
    double s0 = 0, s1 = 0;  // where it starts and ends along the rail (arc length)
};

// Frames sampled along a run: point, tangent and the "side" axis R (the frame's x; its y is T x R).
struct Sample {
    double t, s;
    ON_3dPoint p;
    ON_3dVector T, R;
};

// The transform taking plane a onto plane b (origin to origin, axes to axes).
ON_Xform planeToPlane(const ON_Plane& a, const ON_Plane& b)
{
    ON_Xform x;
    x.Rotation(a, b);
    return x;
}

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// Turns v round `axis` by `angle`.
ON_3dVector turned(const ON_3dVector& v, const ON_3dVector& axis, double angle)
{
    ON_Xform r;
    r.Rotation(angle, axis, ON_3dPoint::Origin);
    return r * v;
}

// The smallest turn taking direction a to direction b, applied to v.
ON_3dVector minimalTurn(const ON_3dVector& v, const ON_3dVector& a, const ON_3dVector& b)
{
    ON_3dVector axis = ON_CrossProduct(a, b);
    const double sn = axis.Length(), cs = a * b;
    if (sn < 1e-14) return cs > 0 ? v : -v;  // straight on, or straight back
    axis /= sn;
    return turned(v, axis, std::atan2(sn, cs));
}

// One step of the double-reflection rule: carries R from (p0, T0) to (p1, T1) turning as little as
// possible about the curve (a frame that does not twist for no reason).
ON_3dVector carry(const ON_3dPoint& p0, const ON_3dVector& T0, const ON_3dVector& R0, const ON_3dPoint& p1,
                  const ON_3dVector& T1)
{
    const ON_3dVector v1 = p1 - p0;
    const double c1 = v1 * v1;
    if (c1 < 1e-24) return minimalTurn(R0, T0, T1);
    const ON_3dVector rL = R0 - (2 / c1) * (v1 * R0) * v1;
    const ON_3dVector tL = T0 - (2 / c1) * (v1 * T0) * v1;
    const ON_3dVector v2 = T1 - tL;
    const double c2 = v2 * v2;
    ON_3dVector r = c2 < 1e-24 ? rL : rL - (2 / c2) * (v2 * rL) * v2;
    // Keep it exactly square to the tangent.
    r = r - (r * T1) * T1;
    return unit(r);
}

ON_3dVector roadSide(const ON_3dVector& T, const ON_3dVector& up, const ON_3dVector& fallback)
{
    ON_3dVector n = up - (up * T) * T;  // "up" square to the rail
    if (!n.Unitize()) return fallback;
    return unit(ON_CrossProduct(n, T));  // the side: so that the frame's y (T x R) is "up"
}

// Distance from p to the surface, by Newton from a good guess (u, v).
double distanceNear(const ON_Surface& s, const ON_3dPoint& p, double u, double v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    double bu = std::clamp(u, du.Min(), du.Max()), bv = std::clamp(v, dv.Min(), dv.Max());
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        s.Ev1Der(bu, bv, q, su, sv);
        const ON_3dVector r = q - p;
        const double a = su * su, b = su * sv, c = sv * sv, e = -(r * su), f = -(r * sv);
        const double det = a * c - b * b;
        if (std::abs(det) < 1e-300) break;
        const double nu = std::clamp(bu + (e * c - b * f) / det, du.Min(), du.Max());
        const double nv = std::clamp(bv + (a * f - b * e) / det, dv.Min(), dv.Max());
        if (std::abs(nu - bu) + std::abs(nv - bv) < 1e-14) break;
        bu = nu;
        bv = nv;
    }
    return s.PointAt(bu, bv).DistanceTo(p);
}

class Sweeper {
public:
    Sweeper(const ON_Curve& rail, SweepFrame frame, bool closed, const ON_3dVector& up, double tol,
            std::function<ON_3dVector(const ON_3dPoint&)> surfaceNormal = {})
        : m_frame(frame), m_up(unit(up)), m_tol(tol), m_surfaceNormal(std::move(surfaceNormal))
    {
        if (m_frame == SweepFrame::AlignWithSurface && !m_surfaceNormal) m_frame = SweepFrame::Roadlike;
        splitRail(rail, closed);
        sampleFrames();
    }
    bool ok() const { return !m_runs.empty(); }
    size_t runs() const { return m_runs.size(); }
    bool loop() const { return m_loop; }

    // The frame at parameter t of run r: origin on the rail, z along it.
    ON_Plane frameAt(size_t r, double t) const
    {
        const std::vector<Sample>& S = m_samples[r];
        const ON_Curve& c = *m_runs[r].curve;
        const ON_3dPoint p = c.PointAt(t);
        const ON_3dVector T = unit(c.TangentAt(t));
        size_t i = 0;
        while (i + 1 < S.size() && S[i + 1].t <= t) ++i;
        ON_3dVector R;
        double s = S[i].s + S[i].p.DistanceTo(p);
        if (m_frame != SweepFrame::Freeform) {
            R = roadSide(T, upAt(p), S[i].R);
        } else {
            R = carry(S[i].p, S[i].T, S[i].R, p, T);
            // A closed rail's leftover twist, spread evenly round the loop.
            if (m_twist != 0 && m_length > 0) R = turned(R, T, -m_twist * s / m_length);
        }
        return ON_Plane(p, R, ON_CrossProduct(T, R));
    }

    // Where along the rail (arc length) a point is closest; also the run and parameter there.
    double locate(const ON_Curve& profile, size_t& run, double& t) const
    {
        double best = 1e300, bs = 0;
        for (int j = 0; j <= 32; ++j) {
            const ON_3dPoint q = profile.PointAt(profile.Domain().ParameterAt(j / 32.0));
            for (size_t r = 0; r < m_runs.size(); ++r) {
                const double tt = closestParameter(*m_runs[r].curve, q);
                const double d = m_runs[r].curve->PointAt(tt).DistanceTo(q);
                if (d < best - 1e-12) {
                    best = d;
                    run = r;
                    t = tt;
                    bs = arcAt(r, tt);
                }
            }
        }
        return bs;
    }

    // The same for one point.
    double locatePoint(const ON_3dPoint& q, size_t& run, double& t) const
    {
        double best = 1e300, bs = 0;
        for (size_t r = 0; r < m_runs.size(); ++r) {
            const double tt = closestParameter(*m_runs[r].curve, q);
            const double d = m_runs[r].curve->PointAt(tt).DistanceTo(q);
            if (d < best - 1e-12) {
                best = d;
                run = r;
                t = tt;
                bs = arcAt(r, tt);
            }
        }
        return bs;
    }

    double arcAt(size_t r, double t) const
    {
        const std::vector<Sample>& S = m_samples[r];
        size_t i = 0;
        while (i + 1 < S.size() && S[i + 1].t <= t) ++i;
        return S[i].s + S[i].p.DistanceTo(m_runs[r].curve->PointAt(t));
    }
    double length() const { return m_length; }
    const Run& run(size_t r) const { return m_runs[r]; }
    // Whether run r meets the next one (or the first, round a closed rail) at a corner.
    bool cornerAfter(size_t r) const { return r + 1 < m_runs.size() || (m_loop && m_runs.size() > 1); }
    bool cornerBefore(size_t r) const { return r > 0 || (m_loop && m_runs.size() > 1); }
    size_t next(size_t r) const { return (r + 1) % m_runs.size(); }
    size_t prev(size_t r) const { return (r + m_runs.size() - 1) % m_runs.size(); }

private:
    void splitRail(const ON_Curve& rail, bool closed)
    {
        // Pieces, split further where a free-form piece has a corner.
        std::vector<std::unique_ptr<ON_Curve>> pieces;
        for (auto& seg : explodeCurve(rail, m_tol)) {
            std::vector<double> cuts;
            double t0 = seg->Domain().Min();
            const double t1 = seg->Domain().Max();
            double t = 0;
            while (seg->GetNextDiscontinuity(ON::continuity::G1_continuous, t0, t1, &t) && t < t1 - 1e-12) {
                cuts.push_back(t);
                t0 = t;
            }
            if (cuts.empty()) {
                pieces.push_back(std::move(seg));
                continue;
            }
            double a = seg->Domain().Min();
            cuts.push_back(t1);
            for (double b : cuts) {
                std::unique_ptr<ON_Curve> p(seg->DuplicateCurve());
                if (p && p->Trim(ON_Interval(a, b))) pieces.push_back(std::move(p));
                a = b;
            }
        }
        if (pieces.empty()) return;
        auto smooth = [](const ON_Curve& a, const ON_Curve& b) {
            return unit(a.TangentAt(a.Domain().Max())) * unit(b.TangentAt(b.Domain().Min())) > std::cos(0.5 * ON_PI / 180);
        };
        // Runs: pieces that meet smoothly stay together.
        std::vector<std::vector<std::unique_ptr<ON_Curve>>> groups(1);
        for (size_t i = 0; i < pieces.size(); ++i) {
            if (i > 0 && !smooth(*groups.back().back(), *pieces[i])) groups.emplace_back();
            groups.back().push_back(std::move(pieces[i]));
        }
        m_loop = closed && rail.IsClosed();
        if (m_loop && groups.size() > 1 && smooth(*groups.back().back(), *groups.front().front())) {
            // Smooth across the rail's own start: the last run carries on into the first.
            auto& last = groups.back();
            for (auto& p : groups.front()) last.push_back(std::move(p));
            groups.front() = std::move(last);
            groups.pop_back();
        }
        for (auto& g : groups) {
            Run r;
            r.curve = g.size() == 1 ? std::move(g[0]) : curveFromSegments(std::move(g), false);
            if (r.curve) m_runs.push_back(std::move(r));
        }
        m_wholeLoop = m_loop && m_runs.size() == 1;
    }

    void sampleFrames()
    {
        m_samples.assign(m_runs.size(), {});
        double s = 0;
        ON_3dVector R;
        bool first = true;
        ON_3dVector lastT;
        for (size_t r = 0; r < m_runs.size(); ++r) {
            const ON_Curve& c = *m_runs[r].curve;
            const int n = 64 * std::max(1, c.SpanCount());
            m_runs[r].s0 = s;
            for (int i = 0; i <= n; ++i) {
                const double t = c.Domain().ParameterAt(double(i) / n);
                const ON_3dPoint p = c.PointAt(t);
                const ON_3dVector T = unit(c.TangentAt(t));
                if (first) {
                    // Any side square to the rail will do; "up" made square to it reads naturally.
                    R = roadSide(T, upAt(p), unit(ON_CrossProduct(T, std::abs(T.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis)));
                    first = false;
                } else if (i == 0) {
                    R = minimalTurn(R, lastT, T);  // a corner: turned by exactly the corner's angle
                } else {
                    const Sample& b = m_samples[r].back();
                    s += b.p.DistanceTo(p);
                    R = m_frame != SweepFrame::Freeform ? roadSide(T, upAt(p), R) : carry(b.p, b.T, R, p, T);
                }
                m_samples[r].push_back({t, s, p, T, R});
            }
            m_runs[r].s1 = s;
            lastT = m_samples[r].back().T;
        }
        m_length = s;
        if (m_frame == SweepFrame::Freeform && m_loop) {
            // Round a closed rail the carried side need not come back to where it started: the difference
            // is spread evenly round the loop so the ends meet.
            const Sample& a = m_samples.front().front();
            ON_3dVector back = m_samples.back().back().R;
            if (!m_wholeLoop) back = minimalTurn(back, m_samples.back().back().T, a.T);
            m_twist = std::atan2(ON_CrossProduct(a.R, back) * a.T, a.R * back);
        }
    }

    // "Up" at a rail point: the surface's normal there (AlignWithSurface), else the fixed one.
    ON_3dVector upAt(const ON_3dPoint& p) const
    {
        if (m_frame == SweepFrame::AlignWithSurface && m_surfaceNormal) {
            const ON_3dVector n = m_surfaceNormal(p);
            if (n.Length() > 1e-12) return unit(n);
        }
        return m_up;
    }

    SweepFrame m_frame;
    ON_3dVector m_up;
    double m_tol;
    std::function<ON_3dVector(const ON_3dPoint&)> m_surfaceNormal;
    std::vector<Run> m_runs;
    std::vector<std::vector<Sample>> m_samples;
    double m_length = 0, m_twist = 0;
    bool m_loop = false, m_wholeLoop = false;
};

// A profile (matched, in frame coordinates) blended between the two nearest along the rail.
ON_NurbsCurve blended(const std::vector<ON_NurbsCurve>& local, const std::vector<double>& at, double s, double loopLength,
                      bool eased = false)
{
    const size_t K = local.size();
    if (K == 1) return local[0];
    size_t k = 0;
    while (k + 1 < K && at[k + 1] <= s) ++k;
    size_t k2 = k + 1;
    double s0 = at[k], s1 = k2 < K ? at[k2] : 0;
    if (s < at[0]) {
        if (loopLength <= 0) return local[0];
        k = K - 1, k2 = 0, s0 = at[K - 1] - loopLength, s1 = at[0];
    } else if (k2 >= K) {
        if (loopLength <= 0) return local[K - 1];
        k2 = 0, s1 = at[0] + loopLength;
    }
    double w = s1 > s0 ? std::clamp((s - s0) / (s1 - s0), 0.0, 1.0) : 0.0;
    if (eased) w = w * w * (3 - 2 * w);  // Local blending (batch 19): slow near each profile, quicker between
    ON_NurbsCurve out = local[k];
    for (int i = 0; i < out.CVCount(); ++i) {
        ON_4dPoint a, b;
        local[k].GetCV(i, a);
        local[k2].GetCV(i, b);
        const ON_4dPoint m((1 - w) * a.x + w * b.x, (1 - w) * a.y + w * b.y, (1 - w) * a.z + w * b.z, (1 - w) * a.w + w * b.w);
        out.SetCV(i, m);
    }
    return out;
}

// Slides each control point along `dir` onto the plane (a mitre at a corner).
void projectAlong(ON_NurbsCurve& c, const ON_Plane& plane, const ON_3dVector& dir)
{
    const double dn = dir * plane.zaxis;
    if (std::abs(dn) < 1e-12) return;
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint h;
        c.GetCV(i, h);
        const double w = h.w != 0 ? h.w : 1;
        ON_3dPoint p(h.x / w, h.y / w, h.z / w);
        p += ((plane.origin - p) * plane.zaxis / dn) * dir;
        c.SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
    }
}

// Cubic B-spline basis on a knot vector with full end knots (degree 3: knots[0..3] equal, as do the last four).
std::vector<double> cubicBasis(const std::vector<double>& U, int count, double v)
{
    std::vector<double> N(U.size() - 1, 0.0);
    const double vmax = U[U.size() - 1];
    for (size_t i = 0; i + 1 < U.size(); ++i)
        if ((v >= U[i] && v < U[i + 1]) || (v >= vmax && U[i] < vmax && U[i + 1] >= vmax)) N[i] = 1;
    for (int k = 1; k <= 3; ++k)
        for (size_t i = 0; i + k + 1 < U.size(); ++i) {
            double a = 0, b = 0;
            if (U[i + k] > U[i]) a = (v - U[i]) / (U[i + k] - U[i]) * N[i];
            if (U[i + k + 1] > U[i + 1]) b = (U[i + k + 1] - v) / (U[i + k + 1] - U[i + 1]) * N[i + 1];
            N[i] = a + b;
        }
    N.resize(size_t(count));
    return N;
}

// Solves A x = b for several right-hand sides at once (Gaussian elimination with pivoting). False if singular.
bool solveSystem(std::vector<std::vector<double>> A, std::vector<std::vector<ON_4dPoint>>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t p = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[p][c])) p = r;
        if (std::abs(A[p][c]) < 1e-14) return false;
        std::swap(A[c], A[p]);
        std::swap(B[c], B[p]);
        for (size_t r = 0; r < n; ++r) {
            if (r == c || A[r][c] == 0) continue;
            const double f = A[r][c] / A[c][c];
            for (size_t k = c; k < n; ++k) A[r][k] -= f * A[c][k];
            for (size_t k = 0; k < B[r].size(); ++k) {
                ON_4dPoint& x = B[r][k];
                const ON_4dPoint& y = B[c][k];
                x = ON_4dPoint(x.x - f * y.x, x.y - f * y.y, x.z - f * y.z, x.w - f * y.w);
            }
        }
    }
    for (size_t r = 0; r < n; ++r)
        for (auto& x : B[r]) x = ON_4dPoint(x.x / A[r][r], x.y / A[r][r], x.z / A[r][r], x.w / A[r][r]);
    return true;
}

// A cubic surface across sections that all match up (one u knot vector), fitted by least squares with
// `m` control points in v, so it has far fewer structure lines than one through every section. The
// sections sit at v = vs[j] in [0, 1]. Open: the first and last section are kept exactly (corners, caps and
// joins need them). Loop: periodic, the sections going once round (no repeat of the first at the end).
// The surface's v runs over [0, 1] (open) or [0, m] (loop, vs scaled by m).
std::unique_ptr<ON_Brep> fitAcross(const std::vector<ON_NurbsCurve>& secs, const std::vector<double>& vs, int m, bool loop)
{
    const ON_NurbsCurve& c0 = secs[0];
    const int nu = c0.CVCount();
    const bool rational = c0.IsRational();
    const size_t J = secs.size();
    auto cv = [&](size_t j, int i) {
        ON_4dPoint h;
        secs[j].GetCV(i, h);
        if (!rational) h.w = 1;
        return h;
    };
    std::vector<std::vector<ON_4dPoint>> C;  // C[k][i]: control point k across, i along the sections
    std::vector<double> V;                   // opennurbs knots in v
    if (!loop) {
        if (m < 4) m = 4;
        std::vector<double> U = {0, 0, 0, 0};
        for (int k = 1; k <= m - 4; ++k) U.push_back(double(k) / (m - 3));
        U.insert(U.end(), {1, 1, 1, 1});
        // Unknowns: control points 1 .. m-2; the ends are the end sections.
        const int n = m - 2;
        std::vector<std::vector<double>> A(size_t(n), std::vector<double>(size_t(n), 0.0));
        std::vector<std::vector<ON_4dPoint>> B(size_t(n), std::vector<ON_4dPoint>(size_t(nu), ON_4dPoint(0, 0, 0, 0)));
        for (size_t j = 0; j < J; ++j) {
            const std::vector<double> N = cubicBasis(U, m, vs[j]);
            for (int a = 0; a < n; ++a) {
                const double na = N[size_t(a + 1)];
                if (na == 0) continue;
                for (int b = 0; b < n; ++b) A[size_t(a)][size_t(b)] += na * N[size_t(b + 1)];
                for (int i = 0; i < nu; ++i) {
                    const ON_4dPoint p = cv(j, i), f = cv(0, i), l = cv(J - 1, i);
                    const double n0 = N[0], nl = N[size_t(m - 1)];
                    ON_4dPoint& r = B[size_t(a)][size_t(i)];
                    r.x += na * (p.x - n0 * f.x - nl * l.x);
                    r.y += na * (p.y - n0 * f.y - nl * l.y);
                    r.z += na * (p.z - n0 * f.z - nl * l.z);
                    r.w += na * (p.w - n0 * f.w - nl * l.w);
                }
            }
        }
        if (!solveSystem(A, B)) return nullptr;
        std::vector<ON_4dPoint> first, last;
        for (int i = 0; i < nu; ++i) first.push_back(cv(0, i)), last.push_back(cv(J - 1, i));
        C.push_back(first);
        for (auto& row : B) C.push_back(row);
        C.push_back(last);
        V.assign(U.begin() + 1, U.end() - 1);
    } else {
        // Periodic uniform cubic: at v = k + s it blends control points k-1 .. k+2 (mod m).
        if (m < 4) m = 4;
        std::vector<std::vector<double>> A(size_t(m), std::vector<double>(size_t(m), 0.0));
        std::vector<std::vector<ON_4dPoint>> B(size_t(m), std::vector<ON_4dPoint>(size_t(nu), ON_4dPoint(0, 0, 0, 0)));
        for (size_t j = 0; j < J; ++j) {
            const double v = vs[j] * m;
            const int k = std::min(m - 1, int(std::floor(v)));
            const double t = v - k;
            const double w[4] = {(1 - t) * (1 - t) * (1 - t) / 6, (3 * t * t * t - 6 * t * t + 4) / 6,
                                 (-3 * t * t * t + 3 * t * t + 3 * t + 1) / 6, t * t * t / 6};
            int idx[4];
            for (int q = 0; q < 4; ++q) idx[q] = ((k - 1 + q) % m + m) % m;
            for (int a = 0; a < 4; ++a) {
                for (int b = 0; b < 4; ++b) A[size_t(idx[a])][size_t(idx[b])] += w[a] * w[b];
                for (int i = 0; i < nu; ++i) {
                    const ON_4dPoint p = cv(j, i);
                    ON_4dPoint& r = B[size_t(idx[a])][size_t(i)];
                    r = ON_4dPoint(r.x + w[a] * p.x, r.y + w[a] * p.y, r.z + w[a] * p.z, r.w + w[a] * p.w);
                }
            }
        }
        if (!solveSystem(A, B)) return nullptr;
        // Control points D[q] = C[(q - 1) mod m] for q = 0 .. m + 2; knots -2 .. m + 2.
        for (int q = 0; q < m + 3; ++q) C.push_back(B[size_t((q + m - 1) % m)]);
        for (int q = 0; q < m + 5; ++q) V.push_back(double(q - 2));
    }
    const int mv = int(C.size());
    auto* srf = new ON_NurbsSurface(3, rational, c0.Order(), 4, nu, mv);
    for (int i = 0; i < c0.KnotCount(); ++i) srf->m_knot[0][i] = c0.m_knot[i];
    for (int j = 0; j < int(V.size()); ++j) srf->m_knot[1][j] = V[size_t(j)];
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < mv; ++j) {
            const ON_4dPoint& h = C[size_t(j)][size_t(i)];
            if (rational) srf->SetCV(i, j, h);
            else srf->SetCV(i, j, ON_3dPoint(h.x, h.y, h.z));
        }
    if (!srf->IsValid()) {
        delete srf;
        return nullptr;
    }
    auto brep = std::make_unique<ON_Brep>();
    ON_Surface* sp = srf;
    if (!brep->Create(sp) || !brep->IsValid()) {
        delete sp;
        return nullptr;
    }
    return brep;
}

class Sweeper;
void sweepPlaced(const Sweeper& sw, const std::vector<ON_NurbsCurve>& local, const std::vector<double>& at, double tol,
                 double fit, SweepResult& out, bool eased = false);

}  // namespace

SweepResult sweep1(const ON_Curve& rail, const std::vector<const ON_Curve*>& profiles, SweepFrame frame, bool closed,
                   const ON_3dVector& up, double tol, double fit, const SweepExtras* extras)
{
    SweepResult out;
    if (profiles.empty()) {
        out.error = "Select at least one cross-section curve.";
        return out;
    }
    const bool startPt = extras && extras->startPoint.IsValid(), endPt = extras && extras->endPoint.IsValid();
    if ((startPt || endPt) && closed) {
        out.error = "A sweep to a point cannot be closed.";
        return out;
    }
    Sweeper sw(rail, frame, closed, up, tol, extras ? extras->surfaceNormal : std::function<ON_3dVector(const ON_3dPoint&)>{});
    if (!sw.ok()) {
        out.error = "The rail cannot be used.";
        return out;
    }
    // Each profile in the frame at its nearest rail point, in order along the rail.
    struct Placed {
        double s;
        std::unique_ptr<ON_Curve> local;
    };
    std::vector<Placed> placed;
    for (const ON_Curve* p : profiles) {
        size_t r = 0;
        double t = 0;
        const double s = sw.locate(*p, r, t);
        std::unique_ptr<ON_Curve> local(p->DuplicateCurve());
        local->Transform(planeToPlane(sw.frameAt(r, t), ON_xy_plane));
        placed.push_back({s, std::move(local)});
    }
    std::sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.s < b.s; });
    std::vector<const ON_Curve*> raw;
    std::vector<double> at;
    for (const auto& p : placed) {
        raw.push_back(p.local.get());
        at.push_back(p.s);
    }
    std::vector<ON_NurbsCurve> local;
    if (!matchSections(raw, local, out.error)) return out;
    // A point to start or end at (batch 19): a copy of the nearest profile collapsed onto the point, in the frame there.
    auto pointSection = [&](const ON_3dPoint& q, const ON_NurbsCurve& like, double& s) {
        size_t r = 0;
        double t = 0;
        s = sw.locatePoint(q, r, t);
        ON_3dPoint lq = q;
        lq.Transform(planeToPlane(sw.frameAt(r, t), ON_xy_plane));
        ON_NurbsCurve c = like;
        for (int i = 0; i < c.CVCount(); ++i) {
            const double w = c.IsRational() ? c.Weight(i) : 1.0;
            if (c.IsRational()) c.SetCV(i, ON_4dPoint(lq.x * w, lq.y * w, lq.z * w, w));
            else c.SetCV(i, lq);
        }
        return c;
    };
    if (startPt) {
        double s = 0;
        ON_NurbsCurve c = pointSection(extras->startPoint, local.front(), s);
        if (s > at.front() - 1e-9) {
            out.error = "The start point must lie before the first profile along the rail.";
            return out;
        }
        local.insert(local.begin(), c);
        at.insert(at.begin(), s);
    }
    if (endPt) {
        double s = 0;
        ON_NurbsCurve c = pointSection(extras->endPoint, local.back(), s);
        if (s < at.back() + 1e-9) {
            out.error = "The end point must lie after the last profile along the rail.";
            return out;
        }
        local.push_back(c);
        at.push_back(s);
    }
    sweepPlaced(sw, local, at, tol, fit, out, extras && extras->localBlend);
    return out;
}

namespace {

// Sections given in frame coordinates (`local`, all alike in structure) at arc lengths `at` along the
// rail, carried along it and fitted into a surface.
void sweepPlaced(const Sweeper& sw, const std::vector<ON_NurbsCurve>& local, const std::vector<double>& at, double tol,
                 double fit, SweepResult& out, bool eased)
{
    const double loopLength = sw.loop() ? sw.length() : 0;

    // The section at parameter t of run r, mitred where the run meets a corner.
    auto section = [&](size_t r, double t, int mitre) {
        const ON_Plane f = sw.frameAt(r, t);
        ON_NurbsCurve c = blended(local, at, sw.arcAt(r, t), loopLength, eased);
        c.Transform(planeToPlane(ON_xy_plane, f));
        if (mitre) {
            // The corner's bisecting plane: half way between the two runs' directions.
            const size_t o = mitre > 0 ? sw.next(r) : sw.prev(r);
            const ON_Curve& oc = *sw.run(o).curve;
            const ON_3dVector here = f.zaxis;
            const ON_3dVector there = unit(oc.TangentAt(mitre > 0 ? oc.Domain().Min() : oc.Domain().Max()));
            const ON_Plane bisector(f.origin, unit(here + there));
            projectAlong(c, bisector, here);
        }
        return c;
    };

    std::vector<std::unique_ptr<ON_Brep>> pieces;
    bool allStraight = true;  // card NODEDRAG: every piece a straight run, one after the other along the rail
    for (size_t r = 0; r < sw.runs(); ++r) {
        const ON_Curve& c = *sw.run(r).curve;
        // A joined run is swept segment by segment: straight ones exactly, curved ones each fitted on their
        // own (one fit across a line meeting an arc would need very many sections), then joined up.
        std::vector<std::pair<ON_Interval, const ON_Curve*>> parts;
        if (const auto* pc = ON_PolyCurve::Cast(&c); pc && pc->Count() > 1)
            for (int i = 0; i < pc->Count(); ++i) parts.push_back({pc->SegmentDomain(i), pc->SegmentCurve(i)});
        else
            parts.push_back({c.Domain(), &c});
        const bool wholeLoop = sw.loop() && sw.runs() == 1 && parts.size() == 1;
        for (size_t pi = 0; pi < parts.size(); ++pi) {
            const ON_Interval d = parts[pi].first;
            const int mStart = pi == 0 && sw.cornerBefore(r) ? -1 : 0;
            const int mEnd = pi + 1 == parts.size() && sw.cornerAfter(r) ? 1 : 0;
            std::unique_ptr<ON_Brep> best;
            if (parts[pi].second->IsLinear(tol)) {
                // Straight: sections at the ends and wherever a given profile sits in between, straight
                // between them. Exact, as the profiles change evenly with length along a straight run.
                std::vector<ON_NurbsCurve> secs = {section(r, d.Min(), mStart)};
                const double s0 = sw.arcAt(r, d.Min()), s1 = sw.arcAt(r, d.Max());
                if (local.size() > 1)
                    for (double a : at)
                        if (a > s0 + tol && a < s1 - tol) secs.push_back(section(r, d.ParameterAt((a - s0) / (s1 - s0)), 0));
                secs.push_back(section(r, d.Max(), mEnd));
                auto b = loftMatched(secs, LoftStyle::Straight, false);
                best = std::move(b.brep);
            } else {
                allStraight = false;
                // Where a given profile sits inside this stretch, the sweep may turn (e.g. a pipe's radius
                // changes slope there): cut it there and fit each piece on its own, so a smooth fit does not
                // need many control points to follow the turn.
                std::vector<double> cuts = {d.Min()};
                const double s0 = sw.arcAt(r, d.Min()), s1 = sw.arcAt(r, d.Max());
                if (local.size() > 1)
                    for (double a : at) {
                        if (!(a > s0 + tol && a < s1 - tol)) continue;
                        double lo = d.Min(), hi = d.Max();  // arc length to parameter, by bisection
                        for (int it = 0; it < 60; ++it) {
                            const double mid = 0.5 * (lo + hi);
                            (sw.arcAt(r, mid) < a ? lo : hi) = mid;
                        }
                        cuts.push_back(0.5 * (lo + hi));
                    }
                cuts.push_back(d.Max());
                const bool loopHere = wholeLoop && cuts.size() == 2;
                auto fitStretch = [&](const ON_Interval& dd, int m0, int m1) -> std::unique_ptr<ON_Brep> {
                    std::unique_ptr<ON_Brep> best;
                    const int spans = std::max(1, parts[pi].second->SpanCount());
                    // First: sections sampled closely, and a surface with as few control points across them as
                    // stays within `fit` (few structure lines). More samples if even many points do not do.
                    // Card NODEGAP: a rail of many spans (a plane section of a big form: 250 spans) started past
                    // both limits, so neither way was tried and the sweep failed: start at the limit instead.
                    for (int n = std::min(std::max(32, 8 * spans), 256); n <= 256 && !best; n *= 2) {
                        std::vector<ON_NurbsCurve> secs;
                        std::vector<double> vs;
                        const int count = loopHere ? n : n + 1;
                        for (int j = 0; j < count; ++j) {
                            vs.push_back(double(j) / n);
                            secs.push_back(section(r, dd.ParameterAt(vs.back()), j == 0 ? m0 : (j == n ? m1 : 0)));
                        }
                        for (int m = std::max(4, spans + 3); m <= n / 2 && !best; m += std::max(1, m / 3)) {
                            auto b = fitAcross(secs, vs, m, loopHere);
                            if (!b) break;
                            const ON_Surface& srf = *b->m_F[0].SurfaceOf();
                            const double vscale = loopHere ? m : 1;
                            double worst = 0;
                            for (int j = 0; j < 2 * n && worst <= fit; ++j) {  // at the samples and half way
                                const double f = (j + 0.5) / (2 * n);
                                const ON_NurbsCurve ideal = section(r, dd.ParameterAt(f), 0);
                                for (int q = 0; q <= 12 && worst <= fit; ++q) {
                                    const double u = ideal.Domain().ParameterAt(q / 12.0);
                                    worst = std::max(worst, distanceNear(srf, ideal.PointAt(u), u, f * vscale));
                                }
                            }
                            if (worst <= fit) best = std::move(b);
                        }
                    }
                    // Otherwise: through every section.
                    const int most = std::max(512, 4 * spans);
                    for (int n = std::min(4 * spans, 512); n <= most && !best; n *= 2) {
                        std::vector<ON_NurbsCurve> secs;
                        const int count = loopHere ? n : n + 1;
                        for (int j = 0; j < count; ++j) {
                            const double t = dd.ParameterAt(double(j) / n);
                            secs.push_back(section(r, t, j == 0 ? m0 : (j == n ? m1 : 0)));
                        }
                        auto b = loftMatched(secs, LoftStyle::Normal, loopHere);
                        if (!b.brep) {
                            out.error = b.error;
                            return best;
                        }
                        // How far from the ideal sweep, half way between the sections. The surface's u runs
                        // with the profile's own parameter, and v between the two sections' parameters.
                        double worst = 0;
                        const ON_Surface& srf = *b.brep->m_F[0].SurfaceOf();
                        for (int j = 0; j < n && worst <= fit; ++j) {
                            const double t = dd.ParameterAt((j + 0.5) / n);
                            const ON_NurbsCurve ideal = section(r, t, 0);
                            const double v0 = b.params[size_t(j)], v1 = loopHere && j + 1 == n ? b.params[0] + n : b.params[size_t(j + 1)];
                            for (int q = 0; q <= 12 && worst <= fit; ++q) {
                                const double u = ideal.Domain().ParameterAt(q / 12.0);
                                worst = std::max(worst, distanceNear(srf, ideal.PointAt(u), u, 0.5 * (v0 + v1)));
                            }
                        }
                        if (worst <= fit || n * 2 > most) {
                            best = std::move(b.brep);
                            break;
                        }
                    }
                    return best;
                };
                for (size_t k = 0; k + 1 < cuts.size(); ++k) {
                    auto b = fitStretch(ON_Interval(cuts[k], cuts[k + 1]), k == 0 ? mStart : 0, k + 2 == cuts.size() ? mEnd : 0);
                    if (!b) {
                        if (out.error.empty()) out.error = "The sweep could not be made.";
                        return;
                    }
                    if (k + 2 == cuts.size()) best = std::move(b);
                    else pieces.push_back(std::move(b));
                }
            }
            if (!best) {
                out.error = "The sweep could not be made.";
                return;
            }
            pieces.push_back(std::move(best));
        }
    }
    if (pieces.size() == 1) {
        out.brep = std::move(pieces[0]);
        return;
    }
    // Card NODEDRAG: a polyline rail (a pipe along a polyline took 14 ms of the 421 ms a tower of 30 of them took, most of
    // it the general join looking at every pair of pieces): the straight pieces meet end to end in the order they were
    // made, at the same mitred section, so they are put together and welded as they are. Only when every meeting of two
    // pieces welded (their sections became shared edges); otherwise (and for any other rail) the general join.
    if (allStraight && !sw.loop()) {
        auto openEdges = [](const ON_Brep& b) {
            int n = 0;
            for (int e = 0; e < b.m_E.Count(); ++e)
                if (b.m_E[e].m_ti.Count() == 1) ++n;
            return n;
        };
        int openBefore = 0;
        auto b = std::make_unique<ON_Brep>(*pieces[0]);
        openBefore += openEdges(*pieces[0]);
        for (size_t k = 1; k < pieces.size(); ++k) {
            b->Append(*pieces[k]);
            openBefore += openEdges(*pieces[k]);
        }
        weld(*b, std::max(tol, 1e-6));
        if (openBefore - openEdges(*b) >= 2 * int(pieces.size() - 1)) {
            orientFaces(*b);
            if (b->IsValid()) {
                finishSolid(*b);
                out.brep = std::move(b);
                return;
            }
        }
    }
    std::vector<const ON_Brep*> raws;
    for (const auto& p : pieces) raws.push_back(p.get());
    JoinBrepsResult joined = joinBreps(raws, std::max(tol, 1e-6));
    if (joined.breps.size() == 1 && joined.used[0].size() == pieces.size()) {
        out.brep = std::move(joined.breps[0]);
        return;
    }
    out.error = "The pieces at the rail's corners did not meet.";
}

}  // namespace

SweepResult sweepCircles(const ON_Curve& rail, const std::vector<std::pair<ON_3dPoint, double>>& radii, bool closed,
                         double tol, double fit)
{
    SweepResult out;
    Sweeper sw(rail, SweepFrame::Freeform, closed, ON_3dVector::ZAxis, tol);
    if (!sw.ok() || radii.empty()) {
        out.error = "The path cannot be used.";
        return out;
    }
    // Every circle starts along the frame's x, so they line up and the pipe does not twist.
    std::vector<std::pair<double, double>> byArc;  // arc length, radius
    for (const auto& [p, r] : radii) {
        size_t run = 0;
        double t = 0;
        const double s = sw.locatePoint(p, run, t);
        auto same = std::find_if(byArc.begin(), byArc.end(), [&](const auto& a) { return std::abs(a.first - s) <= tol; });
        if (same != byArc.end()) same->second = r;  // a later radius at the same place replaces the earlier
        else byArc.push_back({s, r});
    }
    std::sort(byArc.begin(), byArc.end());
    std::vector<ON_NurbsCurve> local;
    std::vector<double> at;
    for (const auto& [s, r] : byArc) {
        ON_NurbsCurve c;
        ON_Circle(ON_xy_plane, r).GetNurbForm(c);
        local.push_back(c);
        at.push_back(s);
    }
    sweepPlaced(sw, local, at, tol, fit, out);
    return out;
}

namespace {

// The parameter of `c` nearest `p`: the best of a coarse sampling, then Newton.
double nearestParam(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 64 * std::max(1, c.SpanCount());
    double best = d.Min(), bestD = 1e300;
    for (int i = 0; i <= n; ++i) {
        const double t = d.ParameterAt(double(i) / n);
        const double dd = c.PointAt(t).DistanceTo(p);
        if (dd < bestD) bestD = dd, best = t;
    }
    double t = best;
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const ON_3dVector r = q - p;
        const double f = r * d1, df = d1 * d1 + r * d2;
        if (std::abs(df) < 1e-300) break;
        const double nt = std::clamp(t - f / df, d.Min(), d.Max());
        if (std::abs(nt - t) < 1e-15 * (1 + d.Length())) {
            t = nt;
            break;
        }
        t = nt;
    }
    return c.PointAt(t).DistanceTo(p) <= bestD ? t : best;
}

// A rail measured by length: the parameter at a fraction of the way along (wrapping when closed), and
// back. A table of lengths made once (64 steps a span) answers both quickly.
struct Rail {
    std::unique_ptr<ON_Curve> c;
    double length = 0;
    bool closed = false;
    std::vector<double> tp, len;  // parameters and the length from the start to each
    void measure()
    {
        const ON_Interval d = c->Domain();
        const int spans = std::max(1, c->SpanCount());
        std::vector<double> kv(size_t(spans + 1));
        if (c->SpanCount() < 1 || !c->GetSpanVector(kv.data())) kv = {d.Min(), d.Max()};
        tp = {kv[0]};
        len = {0};
        for (size_t k = 0; k + 1 < kv.size(); ++k)
            for (int i = 1; i <= 64; ++i) {
                const double t = kv[k] + (kv[k + 1] - kv[k]) * i / 64.0;
                len.push_back(len.back() + arcLength(*c, tp.back(), t));
                tp.push_back(t);
            }
        length = len.back();
    }
    double paramAt(double f) const
    {
        if (closed) f -= std::floor(f);
        const double L = std::clamp(f, 0.0, 1.0) * length;
        const size_t k = std::min(size_t(std::upper_bound(len.begin(), len.end(), L) - len.begin()), len.size() - 1);
        if (k == 0) return tp[0];
        const double w = len[k] > len[k - 1] ? (L - len[k - 1]) / (len[k] - len[k - 1]) : 0.0;
        double t = tp[k - 1] + w * (tp[k] - tp[k - 1]);
        // Exact by Newton on the length from the table entry (straight interpolation between entries
        // would put small kinks in the speed along the rail, which the fit then has to chase).
        for (int it = 0; it < 4; ++it) {
            const double f = len[k - 1] + arcLength(*c, tp[k - 1], t) - L;
            const double speed = c->DerivativeAt(t).Length();
            if (!(speed > 0) || std::abs(f) < 1e-12 * (1 + length)) break;
            t = std::clamp(t - f / speed, tp[k - 1], tp[k]);
        }
        return t;
    }
    double fractionAt(double t) const
    {
        const size_t k = std::min(size_t(std::upper_bound(tp.begin(), tp.end(), t) - tp.begin()), tp.size() - 1);
        if (k == 0 || length <= 0) return 0;
        return (len[k - 1] + arcLength(*c, tp[k - 1], std::min(t, tp[k]))) / length;
    }
};

}  // namespace

// One stretch of sections: a few samples per span, each control point of the sections followed along the
// stretch by a cubic with knots at `knots` (least squares, ends exact); spans that miss the ideal by more
// than `fit` / 2 are halved and the stretch fitted again.
std::unique_ptr<ON_Brep> fitSectionsAlong(const std::function<ON_NurbsCurve(double)>& section, double s0, double s1,
                                          const std::vector<double>& knots, double fit)
{
    std::vector<double> breaks{s0};
    for (double t : knots)
        if (t > s0 + 1e-9 * (s1 - s0) && t < s1 - 1e-9 * (s1 - s0) && t - breaks.back() > 1e-6 * (s1 - s0)) breaks.push_back(t);
    breaks.push_back(s1);
    if (breaks.size() < 3) breaks = {s0, 0.5 * (s0 + s1), s1};
    const int per = 6;
    for (int round = 0; round < 10; ++round) {
        std::vector<double> ts;
        for (size_t j = 0; j + 1 < breaks.size(); ++j)
            for (int q = 0; q < per; ++q) ts.push_back(breaks[j] + (breaks[j + 1] - breaks[j]) * q / per);
        ts.push_back(s1);
        std::vector<ON_NurbsCurve> secs;
        for (double t : ts) secs.push_back(section(t));
        const ON_NurbsCurve& c0 = secs[0];
        const bool rational = c0.IsRational();
        const int nu = c0.CVCount();
        // Along the stretch, per control point: x w, y w, z w, and w (rational sections).
        std::vector<std::unique_ptr<ON_NurbsCurve>> rows, wrows;
        for (int i = 0; i < nu; ++i) {
            std::vector<ON_3dPoint> pts, ws;
            for (const auto& c : secs) {
                ON_4dPoint h;
                c.GetCV(i, h);
                if (!rational) h.w = 1;
                pts.emplace_back(h.x, h.y, h.z);
                ws.emplace_back(h.w, 0, 0);
            }
            rows.push_back(fitCurveToSamplesWithBreaks(ts, pts, breaks, 3));
            if (!rows.back()) return nullptr;
            // The first and last sections exactly (stretches meet there; a closed sweep closes).
            rows.back()->SetCV(0, pts.front());
            rows.back()->SetCV(rows.back()->CVCount() - 1, pts.back());
            if (rational) {
                wrows.push_back(fitCurveToSamplesWithBreaks(ts, ws, breaks, 3));
                if (!wrows.back()) return nullptr;
                wrows.back()->SetCV(0, ws.front());
                wrows.back()->SetCV(wrows.back()->CVCount() - 1, ws.back());
            }
        }
        const int nv = rows[0]->CVCount();
        auto srf = std::make_unique<ON_NurbsSurface>(3, rational, c0.Order(), 4, nu, nv);
        for (int k = 0; k < c0.KnotCount(); ++k) srf->SetKnot(0, k, c0.Knot(k));
        for (int k = 0; k < rows[0]->KnotCount(); ++k) srf->SetKnot(1, k, rows[0]->Knot(k));
        for (int i = 0; i < nu; ++i)
            for (int j = 0; j < nv; ++j) {
                ON_3dPoint p;
                rows[size_t(i)]->GetCV(j, p);
                double w = 1;
                if (rational) {
                    ON_3dPoint q;
                    wrows[size_t(i)]->GetCV(j, q);
                    w = q.x;
                }
                srf->SetCV(i, j, ON_4dPoint(p.x, p.y, p.z, w));
            }
        // Check half way between the samples.
        std::vector<bool> bad(breaks.size() - 1, false);
        bool any = false;
        for (size_t k = 0; k + 1 < ts.size(); ++k) {
            const double sm = 0.5 * (ts[k] + ts[k + 1]);
            const ON_NurbsCurve ideal = section(sm);
            for (int q = 0; q <= 12; ++q) {
                const double u = ideal.Domain().ParameterAt(q / 12.0);
                if (srf->PointAt(u, sm).DistanceTo(ideal.PointAt(u)) > 0.5 * fit) {
                    bad[k / per] = true;
                    any = true;
                    break;
                }
            }
        }
        if (!any || breaks.size() > 400) {
            std::unique_ptr<ON_Brep> b(ON_Brep::New());
            ON_Surface* raw = srf.release();
            if (!b->Create(raw)) {
                delete raw;
                return nullptr;
            }
            return b;
        }
        std::vector<double> next;
        for (size_t j = 0; j + 1 < breaks.size(); ++j) {
            next.push_back(breaks[j]);
            if (bad[j]) next.push_back(0.5 * (breaks[j] + breaks[j + 1]));
        }
        next.push_back(breaks.back());
        breaks = std::move(next);
    }
    return nullptr;
}

Sweep2Result sweep2(const ON_Curve& rail1, const ON_Curve& rail2, const std::vector<const ON_Curve*>& profiles,
                    bool maintainHeight, bool closed, double tol, double fit)
{
    Sweep2Result out;
    if (profiles.empty()) {
        out.error = "Select at least one cross-section curve.";
        return out;
    }
    Rail R[2];
    R[0].c.reset(rail1.DuplicateCurve());
    R[1].c.reset(rail2.DuplicateCurve());
    const bool loop = closed && rail1.IsClosed() && rail2.IsClosed();
    for (Rail& r : R) r.closed = loop;
    // The second rail runs the same way as the first (closed: from the point nearest the first's start).
    if (loop) {
        const ON_3dPoint s0 = R[0].c->PointAtStart();
        const double t = nearestParam(*R[1].c, s0);
        if (R[0].c->TangentAt(R[0].c->Domain().Min()) * R[1].c->TangentAt(t) < 0) R[1].c->Reverse();
        R[1].c->ChangeClosedCurveSeam(nearestParam(*R[1].c, s0));
    } else {
        const ON_3dPoint a = R[0].c->PointAtStart(), b = R[0].c->PointAtEnd();
        const ON_3dPoint c0 = R[1].c->PointAtStart(), c1 = R[1].c->PointAtEnd();
        if (a.DistanceTo(c1) + b.DistanceTo(c0) < a.DistanceTo(c0) + b.DistanceTo(c1)) R[1].c->Reverse();
    }
    for (Rail& r : R) {
        r.measure();
        if (!(r.length > tol)) {
            out.error = "A rail has no length.";
            return out;
        }
    }
    // Each profile: where its ends touch the rails (as fractions of their lengths), running rail 1 -> 2.
    struct Placed {
        double station = 0, f0 = 0, f1 = 0;
        std::unique_ptr<ON_Curve> curve;
        size_t index = 0;  // which of `profiles`
    };
    std::vector<Placed> placed;
    const double touch = 10 * tol;
    for (size_t k = 0; k < profiles.size(); ++k) {
        // As NURBS: placing it may stretch it unevenly (MaintainHeight), which an arc cannot follow.
        auto nurbs = std::make_unique<ON_NurbsCurve>();
        if (!profiles[k]->GetNurbForm(*nurbs)) {
            out.badProfiles.push_back(k);
            continue;
        }
        std::unique_ptr<ON_Curve> p(nurbs.release());
        auto dist = [&](const ON_3dPoint& q, const Rail& r, double& t) {
            t = nearestParam(*r.c, q);
            return r.c->PointAt(t).DistanceTo(q);
        };
        double t00, t01, t10, t11;
        const ON_3dPoint e0 = p->PointAtStart(), e1 = p->PointAtEnd();
        const double straight = dist(e0, R[0], t00) + dist(e1, R[1], t11);
        const double crossed = dist(e0, R[1], t01) + dist(e1, R[0], t10);
        double ta = t00, tb = t11;
        if (crossed < straight) {
            p->Reverse();
            ta = t10, tb = t01;
        }
        if (R[0].c->PointAt(ta).DistanceTo(p->PointAtStart()) > touch || R[1].c->PointAt(tb).DistanceTo(p->PointAtEnd()) > touch) {
            out.badProfiles.push_back(k);
            continue;
        }
        Placed pl;
        pl.f0 = R[0].fractionAt(ta);
        pl.f1 = R[1].fractionAt(tb);
        if (loop && std::abs(pl.f0 - pl.f1) > 0.5) (pl.f0 < pl.f1 ? pl.f0 : pl.f1) += 1;  // across the seam
        pl.station = 0.5 * (pl.f0 + pl.f1);
        pl.curve = std::move(p);
        pl.index = k;
        placed.push_back(std::move(pl));
    }
    if (!out.badProfiles.empty()) {
        out.error = "A cross-section does not touch both rails.";
        return out;
    }
    std::sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.station < b.station; });
    // Where along each rail a station lies: straight between the profiles' places (and the rails' ends).
    std::vector<double> st, g0, g1;
    if (loop) {
        for (const auto& p : placed) st.push_back(p.station), g0.push_back(p.f0), g1.push_back(p.f1);
        st.push_back(placed[0].station + 1), g0.push_back(placed[0].f0 + 1), g1.push_back(placed[0].f1 + 1);
    } else {
        st.push_back(0), g0.push_back(0), g1.push_back(0);
        for (const auto& p : placed)
            if (p.station > 1e-9 && p.station < 1 - 1e-9) st.push_back(p.station), g0.push_back(p.f0), g1.push_back(p.f1);
        st.push_back(1), g0.push_back(1), g1.push_back(1);
    }
    auto along = [&](const std::vector<double>& g, double s) {
        size_t j = 0;
        while (j + 2 < st.size() && s > st[j + 1]) ++j;
        const double w = st[j + 1] > st[j] ? std::clamp((s - st[j]) / (st[j + 1] - st[j]), 0.0, 1.0) : 0.0;
        return g[j] + w * (g[j + 1] - g[j]);
    };
    // The frame at a station: from the point on rail 1 towards rail 2 (x), along the rails (z), scale d.
    auto frameAt = [&](double s, ON_3dPoint& P1, ON_3dVector& x, ON_3dVector& y, ON_3dVector& z, double& d) {
        const double t0 = R[0].paramAt(along(g0, s)), t1 = R[1].paramAt(along(g1, s));
        P1 = R[0].c->PointAt(t0);
        const ON_3dPoint P2 = R[1].c->PointAt(t1);
        x = P2 - P1;
        d = x.Length();
        if (!(d > 1e-12)) return false;
        x /= d;
        ON_3dVector T = R[0].c->TangentAt(t0) + R[1].c->TangentAt(t1);
        T -= (T * x) * x;
        if (!T.Unitize()) return false;
        z = T;
        y = ON_CrossProduct(z, x);
        return true;
    };
    // To and from a frame: local x is a fraction of the way across; y and z are scaled the same way, or
    // kept as they are with maintainHeight.
    auto toWorld = [&](double s, ON_Xform& xf) {
        ON_3dPoint P1;
        ON_3dVector x, y, z;
        double d;
        if (!frameAt(s, P1, x, y, z, d)) return false;
        const double k = maintainHeight ? 1.0 : d;
        xf = ON_Xform::IdentityTransformation;
        for (int i = 0; i < 3; ++i) {
            xf.m_xform[i][0] = d * x[i];
            xf.m_xform[i][1] = k * y[i];
            xf.m_xform[i][2] = k * z[i];
            xf.m_xform[i][3] = P1[i];
        }
        return true;
    };
    std::vector<std::unique_ptr<ON_Curve>> localRaw;
    std::vector<double> at;
    for (auto& p : placed) {
        ON_Xform xf;
        if (!toWorld(p.station, xf)) {
            out.error = "The rails meet; a cross-section has no width there.";
            return out;
        }
        ON_Xform inv = xf;
        if (!inv.Invert()) {
            out.error = "The rails meet; a cross-section has no width there.";
            return out;
        }
        p.curve->Transform(inv);
        localRaw.push_back(std::move(p.curve));
        at.push_back(p.station);
    }
    std::vector<const ON_Curve*> raw;
    for (const auto& c : localRaw) raw.push_back(c.get());
    std::vector<ON_NurbsCurve> local;
    if (!matchSections(raw, local, out.error)) return out;
    auto section = [&](double s) {
        // The profile blended between those on either side (going round a closed sweep), in the frame here.
        double sb = s;
        if (loop) {
            while (sb < at[0]) sb += 1;
            while (sb >= at[0] + 1) sb -= 1;
        }
        ON_NurbsCurve c = blended(local, at, sb, loop ? 1.0 : 0.0);
        ON_Xform xf;
        toWorld(s, xf);
        c.Transform(xf);
        return c;
    };
    // Stretches: between neighbouring profiles and the rails' ends, and at the rails' corners.
    std::vector<double> cuts(st.begin(), st.end());
    for (int r = 0; r < 2; ++r) {
        const ON_Interval d = R[r].c->Domain();
        double t = d.Min();
        while (R[r].c->GetNextDiscontinuity(ON::continuity::G1_locus_continuous, t, d.Max(), &t)) {
            const double f = R[r].fractionAt(t);
            // The station where this rail is at fraction f (inverting `along`, which only goes forward).
            const std::vector<double>& g = r == 0 ? g0 : g1;
            for (double base : {0.0, 1.0}) {
                const double ff = f + (loop ? base : 0);
                for (size_t j = 0; j + 1 < st.size(); ++j)
                    if (ff > g[j] + 1e-9 && ff < g[j + 1] - 1e-9) cuts.push_back(st[j] + (ff - g[j]) / (g[j + 1] - g[j]) * (st[j + 1] - st[j]));
                if (!loop) break;
            }
        }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end(), [](double a, double b) { return std::abs(a - b) < 1e-9; }), cuts.end());

    // Where the rails' own knots fall, as stations: the surface gets knots there along the rails, so a
    // rail with many spans (e.g. an offset curve) is followed span by span instead of with very many
    // evenly spaced points.
    std::vector<double> railKnots;
    for (int r = 0; r < 2; ++r) {
        std::vector<double> kv(size_t(std::max(R[r].c->SpanCount(), 0) + 1));
        if (kv.size() < 2 || !R[r].c->GetSpanVector(kv.data())) continue;
        const std::vector<double>& g = r == 0 ? g0 : g1;
        for (double t : kv) {
            const double f = R[r].fractionAt(t);
            for (double base : {0.0, 1.0}) {
                const double ff = f + (loop ? base : 0);
                for (size_t j = 0; j + 1 < st.size(); ++j)
                    if (ff > g[j] + 1e-9 && ff < g[j + 1] - 1e-9) railKnots.push_back(st[j] + (ff - g[j]) / (g[j + 1] - g[j]) * (st[j + 1] - st[j]));
                if (!loop) break;
            }
        }
    }
    std::sort(railKnots.begin(), railKnots.end());

    auto fitStretch = [&](double s0, double s1) { return fitSectionsAlong(section, s0, s1, railKnots, fit); };
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    for (size_t k = 0; k + 1 < cuts.size(); ++k) {
        auto best = fitStretch(cuts[k], cuts[k + 1]);
        if (!best) {
            out.error = "The sweep could not be made.";
            return out;
        }
        pieces.push_back(std::move(best));
    }
    if (pieces.size() == 1) out.brep = std::move(pieces[0]);
    else {
        std::vector<const ON_Brep*> raws;
        for (const auto& p : pieces) raws.push_back(p.get());
        JoinBrepsResult joined = joinBreps(raws, std::max(tol, 1e-6));
        if (joined.breps.size() != 1 || joined.used[0].size() != pieces.size()) {
            out.error = "The pieces of the sweep did not meet.";
            return out;
        }
        out.brep = std::move(joined.breps[0]);
    }
    // How far the rails and the profiles lie from the result: each against the line of the surface it
    // should lie on (the rails along the two side edges, a profile across at its station), found by
    // Newton from the nearest of close samples on that line, over all the pieces.
    auto lineDistance = [&](const ON_Curve& c, int dir, double at, bool atSide, bool farSide) {
        double worst = 0;
        for (int k = 0; k <= 40; ++k) {
            const ON_3dPoint q = c.PointAt(c.Domain().ParameterAt(k / 40.0));
            double best = 1e300;
            for (int fi = 0; fi < out.brep->m_F.Count(); ++fi) {
                const ON_Surface& srf = *out.brep->m_F[fi].SurfaceOf();
                const ON_Interval dv = srf.Domain(1);
                if (!atSide && (at < dv.Min() - 1e-9 || at > dv.Max() + 1e-9)) continue;
                const double c0 = atSide ? (farSide ? srf.Domain(0).Max() : srf.Domain(0).Min()) : std::clamp(at, dv.Min(), dv.Max());
                std::unique_ptr<ON_Curve> line(srf.IsoCurve(dir, c0));
                if (line) best = std::min(best, line->PointAt(nearestParam(*line, q)).DistanceTo(q));
            }
            if (best < 1e300) worst = std::max(worst, best);
        }
        return worst;
    };
    // Rails: lines along v at the first and last u; profiles: lines along u at their stations (the
    // stations here are the surface's v, as the stretches run over the stations).
    out.deviation = std::max(lineDistance(*R[0].c, 1, 0, true, false), lineDistance(*R[1].c, 1, 0, true, true));
    for (size_t k = 0; k < placed.size(); ++k) {
        double sk = placed[k].station;
        if (loop && sk >= cuts.back() - 1e-12) sk -= 1;
        out.deviation = std::max(out.deviation, lineDistance(*profiles[placed[k].index], 0, sk, false, false));
    }
    return out;
}

}  // namespace dn
