// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/VariableSrf.h"

#include <algorithm>
#include <cmath>

#include "core/Cutting.h"
#include "core/ExtendSrf.h"
#include "core/FilletEdge.h"
#include "core/OffsetSrf.h"
#include "core/Rebuild.h"
#include "core/SurfaceIntersect.h"
#include "core/SurfaceTools.h"
#include "core/Sweep.h"

namespace dn {

// ---------------------------------------------------------------------------------------------------------------------
// Handles

double handleValueAt(std::vector<SrfHandle> hs, double t)
{
    if (hs.empty()) return 0;
    std::sort(hs.begin(), hs.end(), [](const SrfHandle& a, const SrfHandle& b) { return a.t < b.t; });
    // Handles at the same place: the later one wins.
    std::vector<SrfHandle> u;
    for (const SrfHandle& x : hs) {
        if (!u.empty() && std::abs(x.t - u.back().t) < 1e-9) u.back() = x;
        else u.push_back(x);
    }
    const size_t n = u.size();
    if (n == 1 || t <= u.front().t) return u.front().value;
    if (t >= u.back().t) return u.back().value;
    // Natural cubic spline: second derivatives M from the tridiagonal system (M at the ends 0).
    std::vector<double> M(n, 0.0);
    if (n > 2) {
        std::vector<double> a(n, 0), b(n, 0), c(n, 0), d(n, 0);
        for (size_t i = 1; i + 1 < n; ++i) {
            const double h0 = u[i].t - u[i - 1].t, h1 = u[i + 1].t - u[i].t;
            a[i] = h0, b[i] = 2 * (h0 + h1), c[i] = h1;
            d[i] = 6 * ((u[i + 1].value - u[i].value) / h1 - (u[i].value - u[i - 1].value) / h0);
        }
        for (size_t i = 2; i + 1 < n; ++i) {  // forward sweep
            const double w = a[i] / b[i - 1];
            b[i] -= w * c[i - 1];
            d[i] -= w * d[i - 1];
        }
        for (size_t i = n - 2; i >= 1; --i) {
            M[i] = (d[i] - (i + 1 < n - 1 ? c[i] * M[i + 1] : 0)) / b[i];
            if (i == 1) break;
        }
    }
    size_t k = 0;
    while (k + 2 < n && t > u[k + 1].t) ++k;
    const double h = u[k + 1].t - u[k].t, A = (u[k + 1].t - t) / h, B = (t - u[k].t) / h;
    return A * u[k].value + B * u[k + 1].value + ((A * A * A - A) * M[k] + (B * B * B - B) * M[k + 1]) * h * h / 6;
}

double offsetHandleValueAt(const std::vector<OffsetHandle>& handles, double u, double v)
{
    if (handles.empty()) return 0;
    // The corners: bilinear between them when all four have handles; else the handles' average.
    auto corner = [&](double cu, double cv) -> const OffsetHandle* {
        for (const OffsetHandle& h : handles)
            if (std::abs(h.u - cu) < 1e-9 && std::abs(h.v - cv) < 1e-9) return &h;
        return nullptr;
    };
    const OffsetHandle *c00 = corner(0, 0), *c10 = corner(1, 0), *c01 = corner(0, 1), *c11 = corner(1, 1);
    double avg = 0;
    for (const OffsetHandle& h : handles) avg += h.value;
    avg /= double(handles.size());
    auto base = [&](double x, double y) {
        if (!(c00 && c10 && c01 && c11)) return avg;
        return (1 - x) * (1 - y) * c00->value + x * (1 - y) * c10->value + (1 - x) * y * c01->value + x * y * c11->value;
    };
    // The others: smooth bumps (Gaussian) through what the base misses there, solved so each handle is met exactly.
    const size_t n = handles.size();
    std::vector<double> r(n);
    bool any = false;
    for (size_t i = 0; i < n; ++i) {
        r[i] = handles[i].value - base(handles[i].u, handles[i].v);
        any = any || std::abs(r[i]) > 1e-12;
    }
    if (!any) return base(u, v);
    const double sigma = 0.35;
    auto phi = [&](double du, double dv) { return std::exp(-(du * du + dv * dv) / (sigma * sigma)); };
    std::vector<std::vector<double>> A(n, std::vector<double>(n + 1));
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = 0; j < n; ++j) A[i][j] = phi(handles[i].u - handles[j].u, handles[i].v - handles[j].v);
        A[i][n] = r[i];
    }
    for (size_t c = 0; c < n; ++c) {  // Gaussian elimination, partial pivoting
        size_t p = c;
        for (size_t i = c + 1; i < n; ++i)
            if (std::abs(A[i][c]) > std::abs(A[p][c])) p = i;
        std::swap(A[c], A[p]);
        if (std::abs(A[c][c]) < 1e-14) continue;
        for (size_t i = 0; i < n; ++i) {
            if (i == c) continue;
            const double f = A[i][c] / A[c][c];
            for (size_t j = c; j <= n; ++j) A[i][j] -= f * A[c][j];
        }
    }
    double out = base(u, v);
    for (size_t i = 0; i < n; ++i)
        if (std::abs(A[i][i]) >= 1e-14) out += A[i][n] / A[i][i] * phi(u - handles[i].u, v - handles[i].v);
    return out;
}

namespace {

// Small dense solve (Gaussian elimination with partial pivoting); false when singular.
template <int N>
bool solve(double A[N][N], double b[N], double x[N])
{
    double M[N][N + 1];
    for (int i = 0; i < N; ++i) {
        for (int j = 0; j < N; ++j) M[i][j] = A[i][j];
        M[i][N] = b[i];
    }
    for (int c = 0; c < N; ++c) {
        int p = c;
        for (int i = c + 1; i < N; ++i)
            if (std::abs(M[i][c]) > std::abs(M[p][c])) p = i;
        if (std::abs(M[p][c]) < 1e-300) return false;
        for (int j = 0; j <= N; ++j) std::swap(M[c][j], M[p][j]);
        for (int i = c + 1; i < N; ++i) {
            const double f = M[i][c] / M[c][c];
            for (int j = c; j <= N; ++j) M[i][j] -= f * M[c][j];
        }
    }
    for (int i = N - 1; i >= 0; --i) {
        double s = M[i][N];
        for (int j = i + 1; j < N; ++j) s -= M[i][j] * x[j];
        x[i] = s / M[i][i];
    }
    return true;
}

std::unique_ptr<ON_Surface> grownCopy(const ON_Surface& s, double grow)
{
    std::unique_ptr<ON_Surface> g(s.DuplicateSurface());
    for (int dir = 0; dir < 2; ++dir) {
        if (g->IsClosed(dir)) continue;
        const ON_Interval d = g->Domain(dir);
        const double e = grow * d.Length();
        if (!g->Extend(dir, ON_Interval(d.Min() - e, d.Max() + e))) {
            auto* n = new ON_NurbsSurface();
            if (!g->GetNurbForm(*n) || !n->Extend(dir, ON_Interval(d.Min() - e, d.Max() + e))) {
                delete n;
                continue;
            }
            g.reset(n);
        }
    }
    return g;
}

std::unique_ptr<ON_Brep> brepFromSurface(std::unique_ptr<ON_Surface> s)
{
    std::unique_ptr<ON_Brep> b(ON_Brep::New());
    ON_Surface* raw = s.release();
    if (!b->Create(raw)) {
        delete raw;
        return nullptr;
    }
    return b;
}

double nearestParam(const ON_Curve& c, const ON_3dPoint& p)
{
    const ON_Interval d = c.Domain();
    const int n = 32 * std::max(1, c.SpanCount());
    double best = d.Min(), bestD = 1e300;
    for (int i = 0; i <= n; ++i) {
        const double s = d.ParameterAt(double(i) / n), dd = c.PointAt(s).DistanceTo(p);
        if (dd < bestD) bestD = dd, best = s;
    }
    double t = best;
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector d1, d2;
        if (!c.Ev2Der(t, q, d1, d2)) break;
        const ON_3dVector r = q - p;
        const double f = r * d1, df = d1 * d1 + r * d2;
        if (std::abs(df) < 1e-300) break;
        t = std::clamp(t - f / df, d.Min(), d.Max());
    }
    return c.PointAt(t).DistanceTo(p) <= bestD ? t : best;
}

ON_3dVector unitNormal(const ON_Surface& s, double u, double v)
{
    ON_3dVector n = s.NormalAt(u, v);
    n.Unitize();
    return n;
}

// The rational quadratic arc from P1 to P2 round c (one span), as FilletSrf's sections.
ON_NurbsCurve arcSection(const ON_3dPoint& P1, const ON_3dPoint& P2, const ON_3dPoint& c)
{
    ON_3dVector a = P1 - c, b = P2 - c;
    const double r = 0.5 * (a.Length() + b.Length());
    a.Unitize();
    b.Unitize();
    const double cosT = std::clamp(a * b, -0.999, 1.0);
    const double half = 0.5 * std::acos(cosT);
    ON_3dVector mid = a + b;
    if (!mid.Unitize()) mid = a;
    const ON_3dPoint M = c + (r / std::cos(half)) * mid;
    ON_NurbsCurve arc(3, true, 3, 3);
    arc.m_knot[0] = arc.m_knot[1] = 0;
    arc.m_knot[2] = arc.m_knot[3] = 1;
    const double wt = std::cos(half);
    arc.SetCV(0, ON_4dPoint(P1.x, P1.y, P1.z, 1));
    arc.SetCV(1, ON_4dPoint(M.x * wt, M.y * wt, M.z * wt, wt));
    arc.SetCV(2, ON_4dPoint(P2.x, P2.y, P2.z, 1));
    return arc;
}

ON_NurbsCurve lineSection(const ON_3dPoint& P1, const ON_3dPoint& P2)
{
    ON_NurbsCurve line(3, false, 2, 2);
    line.m_knot[0] = 0;
    line.m_knot[1] = 1;
    line.SetCV(0, P1);
    line.SetCV(1, P2);
    return line;
}

// A blend's quintic from P1 to P2: its first three and last three points along the faces (towards M, where the faces'
// tangents at the feet meet), `bulge` how far out they reach.
ON_NurbsCurve blendSection(const ON_3dPoint& P1, const ON_3dPoint& P2, const ON_3dPoint& c, double bulge)
{
    ON_3dVector a = P1 - c, b = P2 - c;
    const double r = 0.5 * (a.Length() + b.Length());
    a.Unitize();
    b.Unitize();
    const double half = 0.5 * std::acos(std::clamp(a * b, -0.999, 1.0));
    ON_3dVector mid = a + b;
    if (!mid.Unitize()) mid = a;
    const ON_3dPoint M = c + (r / std::cos(half)) * mid;
    const double f1 = std::clamp(0.35 * bulge, 0.02, 0.9), f2 = std::clamp(0.7 * bulge, f1 + 0.02, 0.96);
    ON_NurbsCurve q(3, false, 6, 6);
    for (int k = 0; k < 5; ++k) q.m_knot[k] = 0;
    for (int k = 5; k < 10; ++k) q.m_knot[k] = 1;
    q.SetCV(0, P1);
    q.SetCV(1, P1 + f1 * (M - P1));
    q.SetCV(2, P1 + f2 * (M - P1));
    q.SetCV(3, P2 + f2 * (M - P2));
    q.SetCV(4, P2 + f1 * (M - P2));
    q.SetCV(5, P2);
    return q;
}

enum class Where { Inside, OutAlong, OutAcross };

}  // namespace

// ---------------------------------------------------------------------------------------------------------------------
// The setup

struct VariableSrf::Impl {
    enum class Mode { Between, ToRail, FromCurve } mode = Mode::Between;
    std::unique_ptr<ON_Brep> A, B;          // the picked surfaces (A null for FromCurve)
    std::unique_ptr<ON_Surface> G1, G2;     // their surfaces grown (the feet are found on these)
    const ON_Surface* S1 = nullptr;         // the surfaces themselves
    const ON_Surface* S2 = nullptr;
    std::unique_ptr<ON_Curve> C;            // the rail: where the (grown) surfaces meet; the rail curve; the curve
    std::shared_ptr<ON_Curve> shown;        // the rail from t = 0 to 1
    double s0 = 0, s1 = 1;                  // the rail's parameters at t = 0 and t = 1
    double o1 = 1, o2 = 1;                  // which way along each surface's own normal the ball sits
    ON_3dPoint pick1, pick2;
    int along1 = 0, along2 = 0;             // the (u, v) direction each side runs along
    double tol = 0.001, scale = 1;

    double sOf(double t) const { return s0 + t * (s1 - s0); }
    double tOf(double s) const { return (s - s0) / (s1 - s0); }
    double tMin() const { return mode == Mode::Between ? tOf(C->Domain().Min()) : 0.0; }
    double tMax() const { return mode == Mode::Between ? tOf(C->Domain().Max()) : 1.0; }

    Where where(const ON_Surface& S, const ON_2dPoint& q, int along) const
    {
        const ON_Interval du = S.Domain(0), dv = S.Domain(1);
        const double eu = 1e-7 * du.Length(), ev = 1e-7 * dv.Length();
        const bool outU = q.x < du.Min() - eu || q.x > du.Max() + eu, outV = q.y < dv.Min() - ev || q.y > dv.Max() + ev;
        if (!outU && !outV) return Where::Inside;
        if ((along == 0 && outV) || (along == 1 && outU)) return Where::OutAcross;
        return Where::OutAlong;
    }

    // The ball of radius r at rail parameter t (Between): feet (u, v) on G1, G2 with the centre in the plane across the
    // rail at its point there.
    bool ballBetween(double t, double r, SrfStation& st, const SrfStation* seed) const
    {
        const double s = sOf(t);
        ON_3dPoint P;
        ON_3dVector T;
        if (!C->EvTangent(s, P, T)) return false;
        double x[4];
        if (seed && seed->ok) {
            x[0] = seed->uv1.x, x[1] = seed->uv1.y, x[2] = seed->uv2.x, x[3] = seed->uv2.y;
            nearestOnSurfaceNear(*G1, P, x[0], x[1]);
            nearestOnSurfaceNear(*G2, P, x[2], x[3]);
        } else {
            nearestOnSurface(*G1, P, x[0], x[1]);
            nearestOnSurface(*G2, P, x[2], x[3]);
        }
        // A first centre: r from both tangent planes, in the plane across the rail.
        {
            const ON_3dVector n1 = unitNormal(*G1, x[0], x[1]), n2 = unitNormal(*G2, x[2], x[3]);
            double M[3][3] = {{n1.x, n1.y, n1.z}, {n2.x, n2.y, n2.z}, {T.x, T.y, T.z}};
            double b[3] = {o1 * r, o2 * r, 0}, c[3];
            if (solve<3>(M, b, c)) {
                const ON_3dPoint c0 = P + ON_3dVector(c[0], c[1], c[2]);
                nearestOnSurfaceNear(*G1, c0, x[0], x[1]);
                nearestOnSurfaceNear(*G2, c0, x[2], x[3]);
            }
        }
        auto F = [&](const double* y, double* f) {
            const ON_3dPoint c1 = G1->PointAt(y[0], y[1]) + o1 * r * unitNormal(*G1, y[0], y[1]);
            const ON_3dPoint c2 = G2->PointAt(y[2], y[3]) + o2 * r * unitNormal(*G2, y[2], y[3]);
            f[0] = c1.x - c2.x, f[1] = c1.y - c2.y, f[2] = c1.z - c2.z;
            f[3] = (c1 - P) * T;
        };
        const double h[4] = {1e-7 * G1->Domain(0).Length(), 1e-7 * G1->Domain(1).Length(), 1e-7 * G2->Domain(0).Length(),
                             1e-7 * G2->Domain(1).Length()};
        double f[4];
        bool converged = false;
        for (int it = 0; it < 40; ++it) {
            F(x, f);
            const double err = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[3] * f[3]);
            if (err < 1e-9 * scale) {
                converged = true;
                break;
            }
            double J[4][4];
            for (int j = 0; j < 4; ++j) {
                double y[4] = {x[0], x[1], x[2], x[3]}, g[4];
                y[j] += h[j];
                F(y, g);
                for (int i = 0; i < 4; ++i) J[i][j] = (g[i] - f[i]) / h[j];
            }
            double minus[4] = {-f[0], -f[1], -f[2], -f[3]}, dx[4];
            if (!solve<4>(J, minus, dx)) break;
            // Damped: halve until the miss drops.
            double step = 1;
            for (int k = 0; k < 12; ++k, step *= 0.5) {
                double y[4], g[4];
                for (int i = 0; i < 4; ++i) y[i] = x[i] + step * dx[i];
                F(y, g);
                if (std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2] + g[3] * g[3]) < err) {
                    std::copy(y, y + 4, x);
                    break;
                }
            }
        }
        if (!converged) {
            F(x, f);
            converged = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]) < 1e-3 * tol && std::abs(f[3]) < 1e-3 * tol;
        }
        // Started from a neighbour's feet and lost (a seam, a sharp turn): once more from the nearest points.
        if (!converged && seed && seed->ok) return ballBetween(t, r, st, nullptr);
        st.t = t;
        st.rail = P;
        st.uv1 = ON_2dPoint(x[0], x[1]);
        st.uv2 = ON_2dPoint(x[2], x[3]);
        st.foot1 = G1->PointAt(x[0], x[1]);
        st.foot2 = G2->PointAt(x[2], x[3]);
        st.centre = 0.5 * (st.foot1 + o1 * r * unitNormal(*G1, x[0], x[1]) + st.foot2 + o2 * r * unitNormal(*G2, x[2], x[3]));
        st.radius = r;
        st.ok = converged;
        if (!converged) st.why = "The ball does not fit between the surfaces here (the value is too large).";
        return converged;
    }

    // ToRail: the ball touching surface 1 at the rail's point and touching surface 2: its radius found.
    bool ballToRail(double t, SrfStation& st, const SrfStation* seed) const
    {
        const ON_3dPoint P = C->PointAt(sOf(t));
        double u1 = 0, v1 = 0;
        if (seed && seed->ok) u1 = seed->uv1.x, v1 = seed->uv1.y, nearestOnSurfaceNear(*S1, P, u1, v1);
        else nearestOnSurface(*S1, P, u1, v1);
        const ON_3dPoint Q = S1->PointAt(u1, v1);
        const ON_3dVector n1 = unitNormal(*S1, u1, v1);
        double x[3];
        if (seed && seed->ok) x[0] = seed->radius, x[1] = seed->uv2.x, x[2] = seed->uv2.y;
        else {
            nearestOnSurface(*G2, Q, x[1], x[2]);
            x[0] = std::max(Q.DistanceTo(G2->PointAt(x[1], x[2])), 10 * tol);
        }
        auto F = [&](const double* y, double* f) {
            const ON_3dPoint c1 = Q + o1 * y[0] * n1;
            const ON_3dPoint c2 = G2->PointAt(y[1], y[2]) + o2 * y[0] * unitNormal(*G2, y[1], y[2]);
            f[0] = c1.x - c2.x, f[1] = c1.y - c2.y, f[2] = c1.z - c2.z;
        };
        const double h[3] = {1e-7 * scale, 1e-7 * G2->Domain(0).Length(), 1e-7 * G2->Domain(1).Length()};
        double f[3];
        bool converged = false;
        for (int it = 0; it < 50; ++it) {
            F(x, f);
            const double err = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
            if (err < 1e-9 * scale) {
                converged = true;
                break;
            }
            double J[3][3];
            for (int j = 0; j < 3; ++j) {
                double y[3] = {x[0], x[1], x[2]}, g[3];
                y[j] += h[j];
                F(y, g);
                for (int i = 0; i < 3; ++i) J[i][j] = (g[i] - f[i]) / h[j];
            }
            double minus[3] = {-f[0], -f[1], -f[2]}, dx[3];
            if (!solve<3>(J, minus, dx)) break;
            double step = 1;
            for (int k = 0; k < 12; ++k, step *= 0.5) {
                double y[3], g[3];
                for (int i = 0; i < 3; ++i) y[i] = x[i] + step * dx[i];
                if (y[0] <= 0) continue;
                F(y, g);
                if (std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) < err) {
                    std::copy(y, y + 3, x);
                    break;
                }
            }
        }
        st.t = t;
        st.rail = Q;
        st.uv1 = ON_2dPoint(u1, v1);
        st.uv2 = ON_2dPoint(x[1], x[2]);
        st.foot1 = Q;
        st.foot2 = G2->PointAt(x[1], x[2]);
        st.radius = x[0];
        st.centre = Q + o1 * x[0] * n1;
        st.ok = converged && x[0] > tol;
        if (!st.ok && seed && seed->ok) return ballToRail(t, st, nullptr);
        if (!st.ok) st.why = "No fillet from the rail reaches the other surface here.";
        return st.ok;
    }

    // FromCurve: the ball of radius r through the curve's point (in the plane across the curve) touching surface 2.
    bool ballFromCurve(double t, double r, SrfStation& st, const SrfStation* seed) const
    {
        ON_3dPoint Q;
        ON_3dVector T;
        if (!C->EvTangent(sOf(t), Q, T)) return false;
        double u = 0, v = 0;
        if (seed && seed->ok) u = seed->uv2.x, v = seed->uv2.y, nearestOnSurfaceNear(*G2, Q, u, v);
        else nearestOnSurface(*G2, Q, u, v);
        const ON_3dPoint F0 = G2->PointAt(u, v);
        ON_3dVector e1 = F0 - Q;
        e1 = e1 - (e1 * T) * T;
        const double D = e1.Length();
        if (!e1.Unitize()) {
            st.ok = false;
            st.why = "The curve touches the surface here.";
            return false;
        }
        ON_3dVector e2 = ON_CrossProduct(T, e1);
        e2.Unitize();
        // The side: towards the picked part.
        const double side = (pick2 - F0) * e2 >= 0 ? 1.0 : -1.0;
        double theta = side * std::acos(std::clamp((D - r) / r, -1.0, 1.0));
        if (seed && seed->ok) {
            const ON_3dVector w = seed->centre - Q;
            theta = std::atan2(w * e2, w * e1);
        }
        double x[3] = {theta, u, v};
        auto F = [&](const double* y, double* f) {
            const ON_3dPoint c1 = Q + r * (std::cos(y[0]) * e1 + std::sin(y[0]) * e2);
            const ON_3dPoint c2 = G2->PointAt(y[1], y[2]) + o2 * r * unitNormal(*G2, y[1], y[2]);
            f[0] = c1.x - c2.x, f[1] = c1.y - c2.y, f[2] = c1.z - c2.z;
        };
        const double h[3] = {1e-8, 1e-7 * G2->Domain(0).Length(), 1e-7 * G2->Domain(1).Length()};
        double f[3];
        bool converged = false;
        for (int it = 0; it < 50; ++it) {
            F(x, f);
            const double err = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
            if (err < 1e-9 * scale) {
                converged = true;
                break;
            }
            double J[3][3];
            for (int j = 0; j < 3; ++j) {
                double y[3] = {x[0], x[1], x[2]}, g[3];
                y[j] += h[j];
                F(y, g);
                for (int i = 0; i < 3; ++i) J[i][j] = (g[i] - f[i]) / h[j];
            }
            double minus[3] = {-f[0], -f[1], -f[2]}, dx[3];
            if (!solve<3>(J, minus, dx)) break;
            double step = 1;
            for (int k = 0; k < 12; ++k, step *= 0.5) {
                double y[3], g[3];
                for (int i = 0; i < 3; ++i) y[i] = x[i] + step * dx[i];
                F(y, g);
                if (std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]) < err) {
                    std::copy(y, y + 3, x);
                    break;
                }
            }
        }
        st.t = t;
        st.rail = Q;
        st.foot1 = Q;
        st.uv2 = ON_2dPoint(x[1], x[2]);
        st.foot2 = G2->PointAt(x[1], x[2]);
        st.centre = Q + r * (std::cos(x[0]) * e1 + std::sin(x[0]) * e2);
        st.radius = r;
        st.ok = converged && D <= 2 * r + tol;
        if (!st.ok && seed && seed->ok) return ballFromCurve(t, r, st, nullptr);
        if (!st.ok) st.why = D > 2 * r ? "The curve is farther from the surface than the fillet's diameter here; use a larger radius."
                                       : "The fillet does not fit between the curve and the surface here.";
        return st.ok;
    }
};

VariableSrf::VariableSrf() : m(std::make_unique<Impl>()) {}
VariableSrf::~VariableSrf() = default;

std::unique_ptr<VariableSrf> VariableSrf::between(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB,
                                                  double tol, std::string& why)
{
    if (a.m_F.Count() != 1 || b.m_F.Count() != 1) {
        why = "Pick single surfaces (take a face out of a polysurface with ExtractSrf).";
        return nullptr;
    }
    std::unique_ptr<VariableSrf> out(new VariableSrf());
    Impl& I = *out->m;
    I.mode = Impl::Mode::Between;
    I.tol = tol;
    I.A = std::make_unique<ON_Brep>(a);
    I.B = std::make_unique<ON_Brep>(b);
    I.S1 = I.A->m_F[0].SurfaceOf();
    I.S2 = I.B->m_F[0].SurfaceOf();
    I.pick1 = pickA, I.pick2 = pickB;
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    I.scale = std::max(1.0, box.Diagonal().Length());
    I.G1 = grownCopy(*I.S1, 0.5);
    I.G2 = grownCopy(*I.S2, 0.5);
    // Where they meet (grown, so the rail runs a little past where they stop): the curve nearest the picks.
    auto B1 = brepFromSurface(std::unique_ptr<ON_Surface>(I.G1->DuplicateSurface()));
    auto B2 = brepFromSurface(std::unique_ptr<ON_Surface>(I.G2->DuplicateSurface()));
    if (!B1 || !B2) {
        why = "The surfaces could not be used.";
        return nullptr;
    }
    SurfaceHits hits = intersectBreps(*B1, *B2, 0.1 * tol);
    const ON_3dPoint mid = 0.5 * (pickA + pickB);
    double best = 1e300;
    for (auto& c : hits.curves) {
        const double d = c->PointAt(nearestParam(*c, mid)).DistanceTo(mid);
        if (d < best) best = d, I.C = std::move(c);
    }
    if (!I.C) {
        why = "The surfaces do not meet. Extend them first, or use ConnectSrf.";
        return nullptr;
    }
    // The rail runs where both surfaces really are (not their grown parts): t = 0 .. 1 there.
    const ON_Interval cd = I.C->Domain();
    auto onBoth = [&](double s) {
        const ON_3dPoint p = I.C->PointAt(s);
        double u, v;
        return nearestOnSurface(*I.S1, p, u, v) < 10 * tol && nearestOnSurface(*I.S2, p, u, v) < 10 * tol;
    };
    const double sm = nearestParam(*I.C, mid);
    const int n = 200;
    if (!onBoth(sm)) {
        // The middle of the picks may be off the meeting line's real part: take the nearest sample on both.
        double bestS = std::nan("");
        double bestD = 1e300;
        for (int i = 0; i <= n; ++i) {
            const double s = cd.ParameterAt(double(i) / n);
            if (!onBoth(s)) continue;
            const double d = std::abs(s - sm);
            if (d < bestD) bestD = d, bestS = s;
        }
        if (std::isnan(bestS)) {
            why = "The surfaces do not meet. Extend them first, or use ConnectSrf.";
            return nullptr;
        }
        I.s0 = I.s1 = bestS;
    } else {
        I.s0 = I.s1 = sm;
    }
    auto edge = [&](double from, double dir) {
        const double stepLen = cd.Length() / n;
        double inS = from;
        for (int i = 1; i <= n; ++i) {
            double s = from + dir * stepLen * i;
            if (s < cd.Min() || s > cd.Max()) {
                s = std::clamp(s, cd.Min(), cd.Max());
                if (onBoth(s)) return s;
            }
            if (!onBoth(s)) {
                double x0 = inS, x1 = s;
                for (int k = 0; k < 50; ++k) {
                    const double xm = 0.5 * (x0 + x1);
                    (onBoth(xm) ? x0 : x1) = xm;
                }
                return x0;
            }
            inS = s;
            if (s <= cd.Min() || s >= cd.Max()) return s;
        }
        return inS;
    };
    I.s0 = edge(I.s0, -1);
    I.s1 = edge(I.s1, 1);
    if (I.C->IsClosed() && std::abs(I.s1 - I.s0) >= cd.Length() * (1 - 1e-6)) I.s0 = cd.Min(), I.s1 = cd.Max();
    if (!(I.s1 - I.s0 > 1e-9 * cd.Length())) {
        why = "The surfaces only touch at a point.";
        return nullptr;
    }
    // Which side of each surface the ball sits on: towards the other's picked part.
    for (int k = 0; k < 2; ++k) {
        const ON_Surface& S = k == 0 ? *I.S1 : *I.S2;
        double u, v;
        nearestOnSurface(S, k == 0 ? pickA : pickB, u, v);
        const double d = S.NormalAt(u, v) * ((k == 0 ? pickB : pickA) - (k == 0 ? pickA : pickB));
        (k == 0 ? I.o1 : I.o2) = d < 0 ? -1 : 1;
    }
    // The rail shown for the handles: t = 0 .. 1.
    {
        std::unique_ptr<ON_Curve> part(I.C->DuplicateCurve());
        if (part && (I.s0 > cd.Min() || I.s1 < cd.Max()) && part->Trim(ON_Interval(I.s0, I.s1))) I.shown.reset(part.release());
        else I.shown.reset(I.C->DuplicateCurve());
    }
    // The direction each side runs along on its surface, from a small ball at the middle.
    SrfStation a0, a1;
    const double r0 = 0.02 * I.scale;
    if (I.ballBetween(0.45, r0, a0, nullptr) && I.ballBetween(0.55, r0, a1, &a0)) {
        for (int k = 0; k < 2; ++k) {
            const ON_Surface& S = k == 0 ? *I.S1 : *I.S2;
            const ON_2dPoint q0 = k == 0 ? a0.uv1 : a0.uv2, q1 = k == 0 ? a1.uv1 : a1.uv2;
            (k == 0 ? I.along1 : I.along2) =
                std::abs(q1.x - q0.x) / S.Domain(0).Length() >= std::abs(q1.y - q0.y) / S.Domain(1).Length() ? 0 : 1;
        }
    }
    return out;
}

std::unique_ptr<VariableSrf> VariableSrf::toRail(const ON_Brep& a, const ON_Curve& rail, const ON_Brep& b, const ON_3dPoint& pickB,
                                                 double tol, std::string& why)
{
    if (a.m_F.Count() != 1 || b.m_F.Count() != 1) {
        why = "Pick single surfaces (take a face out of a polysurface with ExtractSrf).";
        return nullptr;
    }
    std::unique_ptr<VariableSrf> out(new VariableSrf());
    Impl& I = *out->m;
    I.mode = Impl::Mode::ToRail;
    I.tol = tol;
    I.A = std::make_unique<ON_Brep>(a);
    I.B = std::make_unique<ON_Brep>(b);
    I.S1 = I.A->m_F[0].SurfaceOf();
    I.S2 = I.B->m_F[0].SurfaceOf();
    I.G2 = grownCopy(*I.S2, 0.5);
    I.C.reset(rail.DuplicateCurve());
    I.s0 = rail.Domain().Min(), I.s1 = rail.Domain().Max();
    I.shown.reset(rail.DuplicateCurve());
    I.pick2 = pickB;
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    I.scale = std::max(1.0, box.Diagonal().Length());
    // The rail must lie on the first surface.
    for (int i = 0; i <= 10; ++i) {
        double u, v;
        if (nearestOnSurface(*I.S1, rail.PointAt(rail.Domain().ParameterAt(i / 10.0)), u, v) > 10 * tol) {
            why = "The rail does not lie on the first surface.";
            return nullptr;
        }
    }
    // Sides: the ball above surface 1 towards surface 2, and on surface 2's side the rail is on.
    const ON_3dPoint Pm = rail.PointAt(rail.Domain().Mid());
    double u, v;
    nearestOnSurface(*I.S1, Pm, u, v);
    double u2, v2;
    nearestOnSurface(*I.S2, Pm, u2, v2);
    const ON_3dPoint F2 = I.S2->PointAt(u2, v2);
    I.o1 = I.S1->NormalAt(u, v) * (pickB - Pm) < 0 ? -1 : 1;
    I.o2 = I.S2->NormalAt(u2, v2) * (Pm - F2) < 0 ? -1 : 1;
    I.pick1 = Pm;
    return out;
}

std::unique_ptr<VariableSrf> VariableSrf::fromCurve(const ON_Curve& curve, const ON_Brep& b, const ON_3dPoint& pickB, double tol,
                                                    std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "Pick a single surface (take a face out of a polysurface with ExtractSrf).";
        return nullptr;
    }
    std::unique_ptr<VariableSrf> out(new VariableSrf());
    Impl& I = *out->m;
    I.mode = Impl::Mode::FromCurve;
    I.tol = tol;
    I.B = std::make_unique<ON_Brep>(b);
    I.S2 = I.B->m_F[0].SurfaceOf();
    I.G2 = grownCopy(*I.S2, 0.5);
    I.C.reset(curve.DuplicateCurve());
    I.s0 = curve.Domain().Min(), I.s1 = curve.Domain().Max();
    I.shown.reset(curve.DuplicateCurve());
    I.pick2 = pickB;
    ON_BoundingBox box = b.BoundingBox();
    box.Union(curve.BoundingBox());
    I.scale = std::max(1.0, box.Diagonal().Length());
    const ON_3dPoint Pm = curve.PointAt(curve.Domain().Mid());
    double u, v;
    if (nearestOnSurface(*I.S2, Pm, u, v) <= tol) {
        why = "The curve lies on the surface; there is nothing to fillet between them.";
        return nullptr;
    }
    I.o2 = I.S2->NormalAt(u, v) * (Pm - I.S2->PointAt(u, v)) < 0 ? -1 : 1;
    return out;
}

ON_3dPoint VariableSrf::railAt(double t) const { return m->C->PointAt(m->sOf(t)); }

double VariableSrf::railParamNear(const ON_3dPoint& p) const
{
    return std::clamp(m->tOf(std::clamp(nearestParam(*m->shown, p), std::min(m->s0, m->s1), std::max(m->s0, m->s1))), 0.0, 1.0);
}

std::shared_ptr<const ON_Curve> VariableSrf::railCurve() const { return m->shown; }

SrfStation VariableSrf::station(double t, double value, VariableKind kind, RailType rail, double width, const SrfStation* seed) const
{
    const Impl& I = *m;
    SrfStation st;
    st.t = t;
    if (I.mode == Impl::Mode::ToRail) {
        I.ballToRail(t, st, seed);
        return st;
    }
    if (I.mode == Impl::Mode::FromCurve) {
        if (!(value > I.tol)) {
            st.why = "The radius must be larger than the tolerance.";
            return st;
        }
        I.ballFromCurve(t, value, st, seed);
        return st;
    }
    // Between: the ball's radius from the value.
    const bool byRadius = kind == VariableKind::Fillet && rail == RailType::RollingBall;
    const double want = kind == VariableKind::Blend ? width : value;
    if (!(want > I.tol)) {
        st.why = kind == VariableKind::Fillet && byRadius ? "The radius must be larger than the tolerance."
                                                          : "The distance must be larger than the tolerance.";
        return st;
    }
    if (byRadius) {
        I.ballBetween(t, want, st, seed);
        return st;
    }
    // The feet `want` from the edge: the radius found by repeated scaling (exact for two planes after one step).
    double r = seed && seed->ok && seed->radius > 0 ? seed->radius : want;
    const SrfStation* from = seed;
    SrfStation tmp;
    for (int it = 0; it < 12; ++it) {
        if (!I.ballBetween(t, r, tmp, from)) {
            st = tmp;
            return st;
        }
        const double d = 0.5 * (tmp.foot1.DistanceTo(tmp.rail) + tmp.foot2.DistanceTo(tmp.rail));
        if (!(d > 1e-12)) break;
        const double next = r * want / d;
        st = tmp;
        from = &st;
        if (std::abs(d - want) < 1e-4 * I.tol) break;
        r = next;
    }
    return st;
}

std::vector<ON_3dPoint> VariableSrf::sectionPoints(const SrfStation& s, VariableKind kind, double bulge, int arcPoints) const
{
    const ON_NurbsCurve c = kind == VariableKind::Chamfer ? lineSection(s.foot1, s.foot2)
                            : kind == VariableKind::Blend ? blendSection(s.foot1, s.foot2, s.centre, bulge)
                                                          : arcSection(s.foot1, s.foot2, s.centre);
    std::vector<ON_3dPoint> out;
    const int n = kind == VariableKind::Chamfer ? 1 : std::max(2, arcPoints);
    for (int i = 0; i <= n; ++i) out.push_back(c.PointAt(c.Domain().ParameterAt(double(i) / n)));
    return out;
}

std::vector<SrfStation> VariableSrf::stations(const std::vector<SrfHandle>& handles, VariableKind kind, RailType rail, double width,
                                              int n) const
{
    std::vector<SrfStation> out;
    const SrfStation* prev = nullptr;
    for (int i = 0; i <= n; ++i) {
        const double t = double(i) / n;
        out.push_back(station(t, handleValueAt(handles, t), kind, rail, width, prev));
        prev = out.back().ok ? &out.back() : nullptr;
    }
    // Feet off their surfaces (across, not past the ends) are bad too.
    if (m->mode != Impl::Mode::FromCurve)
        for (SrfStation& s : out) {
            if (!s.ok) continue;
            const bool off1 = m->mode == Impl::Mode::Between && m->where(*m->S1, s.uv1, m->along1) == Where::OutAcross;
            const bool off2 = m->where(*m->S2, s.uv2, m->along2) == Where::OutAcross;
            if (off1 || off2) {
                s.ok = false;
                s.why = "The value is too large here: the surface runs off the picked surface.";
            }
        }
    return out;
}

namespace {

// The surface cut along a curve given by its (u, v) along a parameter from `from` to `to` (ends on the boundary), the
// part nearest `keep` kept. Null with `why`.
std::unique_ptr<ON_Brep> cutAlong(const ON_Brep& in, const std::function<ON_2dPoint(double)>& uvAt, double from, double to,
                                  const ON_3dPoint& keep, double tol, std::string& why)
{
    const ON_Surface& BS = *in.m_F[0].SurfaceOf();
    const int n = 128;
    std::vector<double> ts;
    std::vector<ON_3dPoint> uvs, xyz;
    ON_2dPoint prev;
    for (int i = 0; i <= n; ++i) {
        const double x = from + (to - from) * i / n;
        ON_2dPoint q = uvAt(x);
        if (i > 0)
            for (int dir = 0; dir < 2; ++dir) {
                if (!BS.IsClosed(dir)) continue;
                const double L = BS.Domain(dir).Length();
                double& c = dir == 0 ? q.x : q.y;
                const double pc = dir == 0 ? prev.x : prev.y;
                while (c - pc > 0.5 * L) c -= L;
                while (pc - c > 0.5 * L) c += L;
            }
        prev = q;
        ts.push_back(x);
        uvs.emplace_back(q.x, q.y, 0);
    }
    // Ends on the boundary exactly; inside the domain all along.
    for (auto& q : uvs)
        for (int dir = 0; dir < 2; ++dir) {
            if (BS.IsClosed(dir)) continue;
            const ON_Interval d = BS.Domain(dir);
            double& c = dir == 0 ? q.x : q.y;
            c = std::clamp(c, d.Min(), d.Max());
            if (std::abs(c - d.Min()) < 1e-6 * d.Length()) c = d.Min();
            if (std::abs(c - d.Max()) < 1e-6 * d.Length()) c = d.Max();
        }
    // Round a closed direction all the way (a closed rail): shifted by whole turns so all of it lies in the domain, its
    // ends on the seam.
    for (int dir = 0; dir < 2; ++dir) {
        if (!BS.IsClosed(dir)) continue;
        const ON_Interval d = BS.Domain(dir);
        double lowest = 1e300;
        for (const auto& q : uvs) lowest = std::min(lowest, dir == 0 ? q.x : q.y);
        const double shift = d.Length() * std::round((d.Min() - lowest) / d.Length());
        for (auto& q : uvs) (dir == 0 ? q.x : q.y) += shift;
        for (size_t e : {size_t(0), uvs.size() - 1}) {
            double& c = dir == 0 ? uvs[e].x : uvs[e].y;
            if (std::abs(c - d.Min()) < 1e-6 * d.Length()) c = d.Min();
            if (std::abs(c - d.Max()) < 1e-6 * d.Length()) c = d.Max();
        }
    }
    for (const auto& q : uvs) xyz.push_back(BS.PointAt(q.x, q.y));
    std::vector<double> kb;
    for (int i = 0; i <= 16; ++i) kb.push_back(from + (to - from) * i / 16);
    auto uvc = fitCurveToSamplesWithBreaks(ts, uvs, kb, 3);
    auto c3 = fitCurveToSamplesWithBreaks(ts, xyz, kb, 3);
    if (!uvc || !c3) {
        why = "The surface could not be cut along it.";
        return nullptr;
    }
    uvc->SetCV(0, uvs.front());
    uvc->SetCV(uvc->CVCount() - 1, uvs.back());
    c3->SetCV(0, xyz.front());
    c3->SetCV(c3->CVCount() - 1, xyz.back());
    uvc->ChangeDimension(2);
    std::vector<FaceCut> cuts(1);
    cuts[0].faceA = 0;
    cuts[0].curve = std::move(c3);
    cuts[0].uvA = std::move(uvc);
    BrepPieces bp = splitAlong(in, cuts, tol);
    if (!bp.whole || bp.regions < 2) {
        why = "The surface could not be cut along it.";
        return nullptr;
    }
    double u, v;
    nearestOnSurface(BS, keep, u, v);
    auto kept = regionBrep(bp, regionAt(bp, 0, BS.PointAt(u, v)));
    if (!kept) why = "The surface could not be cut along it.";
    return kept;
}

// Runs of t where stations are bad.
std::vector<std::pair<double, double>> badRuns(const std::vector<SrfStation>& st)
{
    std::vector<std::pair<double, double>> out;
    for (size_t i = 0; i < st.size(); ++i) {
        if (st[i].ok) continue;
        const double a = i > 0 ? 0.5 * (st[i - 1].t + st[i].t) : st[i].t;
        size_t j = i;
        while (j + 1 < st.size() && !st[j + 1].ok) ++j;
        const double b = j + 1 < st.size() ? 0.5 * (st[j].t + st[j + 1].t) : st[j].t;
        out.emplace_back(a, b);
        i = j;
    }
    return out;
}

}  // namespace

VariableSrfResult VariableSrf::make(const std::vector<SrfHandle>& handles, VariableKind kind, RailType rail, double width, bool trim,
                                    double tol) const
{
    const Impl& I = *m;
    VariableSrfResult out;
    auto valueAt = [&](double t) { return handleValueAt(handles, std::clamp(t, 0.0, 1.0)); };
    // Sections all along t = 0 .. 1 first: any bad one and nothing is made.
    const int n = 96;
    std::vector<SrfStation> st = stations(handles, kind, rail, width, n);
    out.bad = badRuns(st);
    if (!out.bad.empty()) {
        for (const SrfStation& s : st)
            if (!s.ok) {
                out.why = s.why;
                break;
            }
        return out;
    }
    // Between: past the rail's ends the surfaces may still go on (the rail stopped where one of them did): the fillet
    // runs on while both feet are on their surfaces, with the end values.
    double tA = 0, tB = 1;
    std::vector<SrfStation> table = st;
    if (I.mode == Impl::Mode::Between) {
        auto onBoth = [&](const SrfStation& s) {
            return s.ok && I.where(*I.S1, s.uv1, I.along1) == Where::Inside && I.where(*I.S2, s.uv2, I.along2) == Where::Inside;
        };
        for (int dir : {-1, 1}) {
            const double limit = dir < 0 ? I.tMin() : I.tMax();
            const double step = 1.0 / n;
            SrfStation last = dir < 0 ? st.front() : st.back();
            double inT = dir < 0 ? 0.0 : 1.0;
            for (int i = 1; i <= 4 * n; ++i) {
                double t = inT + dir * step;
                if ((dir < 0 && t < limit) || (dir > 0 && t > limit)) break;
                SrfStation s = station(t, valueAt(t), kind, rail, width, &last);
                if (!onBoth(s)) {
                    double x0 = inT, x1 = t;
                    for (int k = 0; k < 40; ++k) {
                        const double xm = 0.5 * (x0 + x1);
                        SrfStation sm = station(xm, valueAt(xm), kind, rail, width, &last);
                        if (onBoth(sm)) x0 = xm, last = sm;
                        else x1 = xm;
                    }
                    inT = x0;
                    break;
                }
                last = s;
                inT = t;
                if (dir < 0) table.insert(table.begin(), s);
                else table.push_back(s);
            }
            (dir < 0 ? tA : tB) = inT;
        }
    }
    auto seedFor = [&](double t) -> const SrfStation* {
        const SrfStation* best = nullptr;
        double bd = 1e300;
        for (const SrfStation& s : table)
            if (s.ok && std::abs(s.t - t) < bd) bd = std::abs(s.t - t), best = &s;
        return best;
    };
    auto stationAt = [&](double t) { return station(t, valueAt(t), kind, rail, width, seedFor(t)); };
    auto section = [&](double t) -> ON_NurbsCurve {
        const SrfStation s = stationAt(t);
        const double bulge = valueAt(t);
        return kind == VariableKind::Chamfer ? lineSection(s.foot1, s.foot2)
               : kind == VariableKind::Blend ? blendSection(s.foot1, s.foot2, s.centre, bulge)
                                             : arcSection(s.foot1, s.foot2, s.centre);
    };
    std::vector<double> knots{tA};
    for (const SrfHandle& h : handles)
        if (h.t > tA + 1e-6 && h.t < tB - 1e-6) knots.push_back(h.t);
    knots.push_back(tB);
    std::sort(knots.begin(), knots.end());
    out.surface = fitSectionsAlong(section, tA, tB, knots, tol);
    if (!out.surface) {
        out.why = "The surface could not be fitted along the rail; try values closer together.";
        return out;
    }
    if (!trim) return out;
    // The surfaces cut where it touches them, the picked parts kept.
    std::string why;
    if (I.mode == Impl::Mode::Between) {
        for (int k = 0; k < 2; ++k) {
            const ON_Brep& in = k == 0 ? *I.A : *I.B;
            auto cut = cutAlong(in, [&](double t) { const SrfStation s = stationAt(t); return k == 0 ? s.uv1 : s.uv2; }, tA, tB,
                                k == 0 ? I.pick1 : I.pick2, tol, why);
            if (!cut) {
                out.why = std::string("The fillet was made, but the ") + (k == 0 ? "first" : "second") +
                          " surface could not be trimmed to it.";
                return out;
            }
            (k == 0 ? out.first : out.second) = std::move(cut);
        }
    } else {
        // The middle section tells which parts to keep: on the first surface the part beyond the rail away from the
        // fillet, on the second the part the fillet comes in from.
        const SrfStation sm = stationAt(0.5);
        if (I.mode == Impl::Mode::ToRail) {
            double u, v;
            nearestOnSurface(*I.S1, sm.foot1, u, v);
            ON_3dVector n1 = unitNormal(*I.S1, u, v), away = sm.foot1 - sm.foot2;
            away = away - (away * n1) * n1;
            away.Unitize();
            auto cut = cutAlong(*I.A, [&](double t) { return stationAt(t).uv1; }, 0, 1, sm.foot1 + 0.05 * I.scale * away, tol, why);
            if (cut) out.first = std::move(cut);
        }
        double u, v;
        nearestOnSurface(*I.S2, sm.foot2, u, v);
        ON_3dVector n2 = unitNormal(*I.S2, u, v), on = sm.foot2 - sm.foot1;
        on = on - (on * n2) * n2;
        on.Unitize();
        ON_3dPoint keep = sm.foot2 + 0.05 * I.scale * on;
        if (I.mode == Impl::Mode::FromCurve) keep = I.pick2;
        auto cut = cutAlong(*I.B, [&](double t) { return stationAt(t).uv2; }, 0, 1, keep, tol, why);
        if (cut) out.second = std::move(cut);
        if (!out.second || (I.mode == Impl::Mode::ToRail && !out.first))
            out.why = "The fillet was made; a surface could not be trimmed to it (its side does not run edge to edge).";
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------------------

std::unique_ptr<ON_Brep> variableOffset(const ON_Brep& b, const std::vector<OffsetHandle>& handles, double tol, std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "Pick a single surface.";
        return nullptr;
    }
    const ON_Surface* s = b.m_F[0].SurfaceOf();
    const ON_Interval du = s->Domain(0), dv = s->Domain(1);
    return offsetFaceVarying(
        b, [&](double u, double v) { return offsetHandleValueAt(handles, du.NormalizedParameterAt(u), dv.NormalizedParameterAt(v)); },
        tol, why);
}

ConnectSurfacesResult connectSurfaces(const ON_Brep& a, const ON_3dPoint& pickA, const ON_Brep& b, const ON_3dPoint& pickB, double radius,
                              double tol)
{
    ConnectSurfacesResult out;
    if (a.m_F.Count() != 1 || b.m_F.Count() != 1) {
        out.why = "Pick single surfaces.";
        return out;
    }
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    const double reach = 1.5 * box.Diagonal().Length();
    // Each surface grown past the open edge nearest its pick, far enough to meet the other.
    std::unique_ptr<ON_Brep> grown[2];
    for (int k = 0; k < 2; ++k) {
        const ON_Brep& in = k == 0 ? a : b;
        const ON_3dPoint pick = k == 0 ? pickA : pickB;
        int best = -1;
        double bestD = 1e300;
        for (int ei = 0; ei < in.m_E.Count(); ++ei) {
            if (in.m_E[ei].m_ti.Count() != 1 || !extendRefusal(in, ei).empty()) continue;
            const double d = in.m_E[ei].PointAt(nearestParam(in.m_E[ei], pick)).DistanceTo(pick);
            if (d < bestD) bestD = d, best = ei;
        }
        if (best < 0) {
            out.why = "The surface has no open edge that can be extended.";
            return out;
        }
        std::string why;
        grown[k] = extendSurface(in, best, reach, why);
        if (!grown[k]) {
            out.why = "A surface could not be extended: " + why;
            return out;
        }
    }
    // Where they meet: each cut there, the part with the pick kept.
    std::unique_ptr<ON_Brep> cut[2];
    for (int k = 0; k < 2; ++k) {
        const ON_Brep& target = *grown[k];
        const ON_Geometry* cutter = grown[1 - k].get();
        BrepPieces bp = cutBrep(target, {cutter}, ON_3dVector::ZeroVector, tol);
        if (!bp.whole || bp.regions < 2) {
            out.why = "The extended surfaces do not meet.";
            return out;
        }
        cut[k] = regionBrep(bp, regionAt(bp, 0, k == 0 ? pickA : pickB));
        if (!cut[k]) {
            out.why = "The surfaces could not be trimmed where they meet.";
            return out;
        }
    }
    if (!(radius > tol)) {
        out.first = std::move(cut[0]);
        out.second = std::move(cut[1]);
        return out;
    }
    FilletSrfResult f = filletSurfaces(*cut[0], pickA, *cut[1], pickB, radius, false, true, tol);
    if (!f.fillet || !f.first || !f.second) {
        out.why = f.why.empty() ? "The fillet could not be made where they meet." : f.why;
        return out;
    }
    out.first = std::move(f.first);
    out.second = std::move(f.second);
    out.fillet = std::move(f.fillet);
    return out;
}

}  // namespace dn
