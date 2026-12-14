// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Rebuild.h"

#include "core/SurfaceTools.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <vector>

#include "core/CurveMath.h"
#include "core/OffsetSrf.h"

namespace dn {

namespace {

using Matrix = std::vector<std::vector<double>>;

// A space of splines along one direction: evenly spaced knots, clamped or periodic, over `dom`.
// `proto` holds the knots; `unique` control points are free (a periodic curve repeats its first
// `degree` ones at the end).
struct Space {
    ON_NurbsCurve proto;
    int unique = 0;
    bool periodic = false;
};

bool makeSpace(Space& sp, int points, int degree, bool periodic, const ON_Interval& dom)
{
    sp.unique = points;
    sp.periodic = periodic;
    if (periodic) {
        std::vector<ON_3dPoint> pts(size_t(points), ON_3dPoint::Origin);
        if (!sp.proto.CreatePeriodicUniformNurbs(3, degree + 1, points, pts.data())) return false;
    } else {
        if (!sp.proto.Create(3, false, degree + 1, points)) return false;
        if (!ON_MakeClampedUniformKnotVector(degree + 1, points, sp.proto.m_knot, 1.0)) return false;
    }
    return sp.proto.SetDomain(dom[0], dom[1]);
}

// A clamped space of `degree` whose knots are these break points (interior ones once each).
bool makeSpaceFromBreaks(Space& sp, const std::vector<double>& breaks, int degree)
{
    const int n = int(breaks.size()) - 1 + degree;
    sp.unique = n;
    sp.periodic = false;
    if (!sp.proto.Create(3, false, degree + 1, n)) return false;
    int k = 0;
    for (int i = 0; i < degree; ++i) sp.proto.m_knot[k++] = breaks.front();
    for (size_t i = 1; i + 1 < breaks.size(); ++i) sp.proto.m_knot[k++] = breaks[i];
    for (int i = 0; i < degree; ++i) sp.proto.m_knot[k++] = breaks.back();
    return k == sp.proto.KnotCount();
}

// B[k][i]: the i-th free basis function at ts[k]. Only `order` functions are non-zero at a parameter:
// those are evaluated on their span (a periodic curve's repeated points add onto the ones they repeat).
Matrix basisMatrix(const Space& sp, const std::vector<double>& ts)
{
    const ON_NurbsCurve& c = sp.proto;
    const int order = c.Order(), n = c.CVCount();
    Matrix B(ts.size(), std::vector<double>(size_t(sp.unique), 0.0));
    std::vector<double> N(size_t(order * order));
    for (size_t k = 0; k < ts.size(); ++k) {
        const int span = ON_NurbsSpanIndex(order, n, c.m_knot, ts[k], 0, 0);
        if (!ON_EvaluateNurbsBasis(order, c.m_knot + span, ts[k], N.data())) continue;
        for (int j = 0; j < order; ++j) B[k][size_t((span + j) % sp.unique)] += N[size_t(j)];
    }
    return B;
}

// Solves the square system A x = b (Gaussian elimination, partial pivoting). False if singular.
bool solveSquare(Matrix A, std::vector<std::vector<double>>& b)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t p = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[p][c])) p = r;
        if (std::abs(A[p][c]) < 1e-14) return false;
        std::swap(A[c], A[p]);
        for (auto& col : b) std::swap(col[c], col[p]);
        for (size_t r = c + 1; r < n; ++r) {
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t j = c; j < n; ++j) A[r][j] -= f * A[c][j];
            for (auto& col : b) col[r] -= f * col[c];
        }
    }
    for (auto& col : b)
        for (size_t c = n; c-- > 0;) {
            double acc = col[c];
            for (size_t j = c + 1; j < n; ++j) acc -= A[c][j] * col[j];
            col[c] = acc / A[c][c];
        }
    return true;
}

// Least squares: the x minimising |B x - q| for each column of values (one per coordinate).
bool leastSquares(const Matrix& B, std::vector<std::vector<double>>& cols)
{
    const size_t m = B.empty() ? 0 : B[0].size();
    Matrix N(m, std::vector<double>(m, 0.0));
    for (const auto& row : B)
        for (size_t i = 0; i < m; ++i)
            if (row[i] != 0)
                for (size_t j = 0; j < m; ++j) N[i][j] += row[i] * row[j];
    std::vector<std::vector<double>> rhs(cols.size(), std::vector<double>(m, 0.0));
    for (size_t c = 0; c < cols.size(); ++c)
        for (size_t k = 0; k < B.size(); ++k)
            for (size_t i = 0; i < m; ++i) rhs[c][i] += B[k][i] * cols[c][k];
    if (!solveSquare(N, rhs)) return false;
    cols = std::move(rhs);
    return true;
}

// An open direction's points: the ends fixed to the first and last samples; with a normal given for
// an end (a pole's), the point next to that end only slides in the plane through the end across that
// normal, so the surface stays smooth at the pole instead of becoming a slight tip.
bool fitOpenRow(const Matrix& B, const std::vector<ON_3dPoint>& q, const ON_3dVector* n0, const ON_3dVector* n1,
                std::vector<ON_3dPoint>& out)
{
    const int m = B.empty() ? 0 : int(B[0].size());
    if (m < 4) n0 = n1 = nullptr;
    // Unknowns: per point 1..m-2, three coordinates, or two (in the plane's directions) for a held one.
    std::vector<int> first(size_t(m), -1), count(size_t(m), 0);
    std::vector<ON_3dVector> e1(static_cast<size_t>(m)), e2(static_cast<size_t>(m));
    int nu = 0;
    for (int i = 1; i + 1 < m; ++i) {
        const ON_3dVector* n = i == 1 ? n0 : i == m - 2 ? n1 : nullptr;
        first[size_t(i)] = nu;
        if (n) {
            ON_Plane pl(ON_3dPoint::Origin, *n);
            e1[size_t(i)] = pl.xaxis, e2[size_t(i)] = pl.yaxis;
            count[size_t(i)] = 2;
        } else count[size_t(i)] = 3;
        nu += count[size_t(i)];
    }
    const ON_3dPoint P0 = q.front(), Pm = q.back();
    auto base = [&](int i) { return i == 1 && n0 ? P0 : i == m - 2 && n1 ? Pm : ON_3dPoint::Origin; };
    Matrix A;
    std::vector<double> rhs;
    for (size_t k = 0; k < q.size(); ++k)
        for (int dim = 0; dim < 3; ++dim) {
            std::vector<double> row(size_t(nu), 0.0);
            double known = B[k][0] * P0[dim] + B[k][size_t(m - 1)] * Pm[dim];
            for (int i = 1; i + 1 < m; ++i) {
                const double w = B[k][size_t(i)];
                if (w == 0) continue;
                const int f = first[size_t(i)];
                if (count[size_t(i)] == 3) row[size_t(f + dim)] = w;
                else {
                    known += w * base(i)[dim];
                    row[size_t(f)] = w * e1[size_t(i)][dim];
                    row[size_t(f + 1)] = w * e2[size_t(i)][dim];
                }
            }
            A.push_back(std::move(row));
            rhs.push_back(q[k][dim] - known);
        }
    std::vector<std::vector<double>> cols{rhs};
    if (nu > 0 && !leastSquares(A, cols)) return false;
    out.assign(size_t(m), ON_3dPoint::Origin);
    out.front() = P0;
    out.back() = Pm;
    for (int i = 1; i + 1 < m; ++i) {
        const size_t f = size_t(first[size_t(i)]);
        out[size_t(i)] = count[size_t(i)] == 3 ? ON_3dPoint(cols[0][f], cols[0][f + 1], cols[0][f + 2])
                                               : base(i) + cols[0][f] * e1[size_t(i)] + cols[0][f + 1] * e2[size_t(i)];
    }
    return true;
}

// The parameter of `c` nearest `p`, by Newton from `t`.
double nearestOnCurve(const ON_Curve& c, const ON_3dPoint& p, double t)
{
    const ON_Interval d = c.Domain();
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
    return t;
}

// The (u, v) of `s` nearest `p`, by Newton from (u, v).
void nearestOnSurfaceFrom(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    for (int it = 0; it < 30; ++it) {
        ON_3dPoint q;
        ON_3dVector su, sv;
        if (!s.Ev1Der(u, v, q, su, sv)) break;
        const ON_3dVector r = q - p;
        const double A = su * su, B = su * sv, C = sv * sv, E = -(r * su), F = -(r * sv);
        const double det = A * C - B * B;
        if (std::abs(det) < 1e-300) break;
        const double nu = std::clamp(u + (E * C - B * F) / det, du.Min(), du.Max());
        const double nv = std::clamp(v + (A * F - B * E) / det, dv.Min(), dv.Max());
        const bool done = std::abs(nu - u) + std::abs(nv - v) < 1e-15 * (du.Length() + dv.Length());
        u = nu, v = nv;
        if (done) break;
    }
}

}  // namespace

std::unique_ptr<ON_NurbsCurve> rebuildCurve(const ON_Curve& c, int points, int degree, bool keepTangents,
                                            double& deviation, std::string& why)
{
    deviation = 0;
    if (degree < 1 || degree > 11) {
        why = "The degree must be between 1 and 11.";
        return nullptr;
    }
    if (points < degree + 1) {
        why = "There must be at least degree + 1 points (" + std::to_string(degree + 1) + " for degree " + std::to_string(degree) + ").";
        return nullptr;
    }
    const bool closed = c.IsClosed();
    if (keepTangents && !closed && points < 4) {
        why = "Keeping the end directions needs at least 4 points.";
        return nullptr;
    }
    const ON_Interval cd = c.Domain();
    const double L = arcLength(c, cd.Min(), cd.Max());
    if (!(L > 0)) {
        why = "The curve has no length.";
        return nullptr;
    }
    // Samples by arc length; the new curve's parameter runs 0..1 with the length.
    const int K = std::max(200, 30 * points);
    std::vector<double> s, lengths;
    for (int k = 0; k < K; ++k) {
        s.push_back(closed ? double(k) / K : double(k) / (K - 1));
        lengths.push_back(s.back() * L);
    }
    const auto ts = parametersAtLengths(c, lengths);
    std::vector<ON_3dPoint> Q;
    for (double t : ts) Q.push_back(c.PointAt(t));

    Space sp;
    if (!makeSpace(sp, points, degree, closed, ON_Interval(0, 1))) {
        why = "The curve could not be made with those settings.";
        return nullptr;
    }
    const Matrix B = basisMatrix(sp, s);
    std::vector<ON_3dPoint> P(static_cast<size_t>(points));
    if (closed) {
        std::vector<std::vector<double>> cols(3, std::vector<double>(Q.size()));
        for (size_t k = 0; k < Q.size(); ++k) cols[0][k] = Q[k].x, cols[1][k] = Q[k].y, cols[2][k] = Q[k].z;
        if (!leastSquares(B, cols)) {
            why = "The curve could not be fitted.";
            return nullptr;
        }
        for (int i = 0; i < points; ++i) P[size_t(i)] = ON_3dPoint(cols[0][size_t(i)], cols[1][size_t(i)], cols[2][size_t(i)]);
    } else {
        // End points fixed; with keepTangents the next ones slide along the end directions:
        // P1 = P0 + a T0, P[n-2] = P[n-1] - b T1. Unknowns: the free points' coordinates, then a, b.
        const ON_3dPoint P0 = Q.front(), Pn = Q.back();
        const ON_3dVector T0 = c.TangentAt(cd.Min()), T1 = c.TangentAt(cd.Max());
        const int n = points;
        const int firstFree = keepTangents ? 2 : 1, lastFree = keepTangents ? n - 3 : n - 2;
        const int nFree = std::max(0, lastFree - firstFree + 1);
        const int m = 3 * nFree + (keepTangents ? 2 : 0);
        Matrix A;
        std::vector<double> rhs;
        for (size_t k = 0; k < Q.size(); ++k)
            for (int dim = 0; dim < 3; ++dim) {
                std::vector<double> row(size_t(m), 0.0);
                double known = B[k][0] * P0[dim] + B[k][size_t(n - 1)] * Pn[dim];
                for (int i = firstFree; i <= lastFree; ++i) row[size_t(3 * (i - firstFree) + dim)] = B[k][size_t(i)];
                if (keepTangents) {
                    known += B[k][1] * P0[dim] + B[k][size_t(n - 2)] * Pn[dim];
                    row[size_t(3 * nFree)] = B[k][1] * T0[dim];
                    row[size_t(3 * nFree + 1)] = -B[k][size_t(n - 2)] * T1[dim];
                }
                A.push_back(std::move(row));
                rhs.push_back(Q[k][dim] - known);
            }
        std::vector<std::vector<double>> cols{rhs};
        if (m > 0 && !leastSquares(A, cols)) {
            why = "The curve could not be fitted.";
            return nullptr;
        }
        P[0] = P0;
        P[size_t(n - 1)] = Pn;
        for (int i = firstFree; i <= lastFree; ++i) {
            const size_t o = size_t(3 * (i - firstFree));
            P[size_t(i)] = ON_3dPoint(cols[0][o], cols[0][o + 1], cols[0][o + 2]);
        }
        if (keepTangents) {
            const double a = std::max(cols[0][size_t(3 * nFree)], 1e-6 * L), b = std::max(cols[0][size_t(3 * nFree + 1)], 1e-6 * L);
            P[1] = P0 + a * T0;
            P[size_t(n - 2)] = Pn - b * T1;
        }
    }
    auto out = std::make_unique<ON_NurbsCurve>(sp.proto);
    for (int j = 0; j < out->CVCount(); ++j) out->SetCV(j, P[size_t(j % points)]);
    // How far the original is from the result: dense samples, each to its nearest point.
    const int D = 4 * K;
    std::vector<double> dl;
    for (int k = 0; k <= D; ++k) dl.push_back(L * k / D);
    const auto dts = parametersAtLengths(c, dl);
    double t = 0;
    for (int k = 0; k <= D; ++k) {
        const ON_3dPoint p = c.PointAt(dts[size_t(k)]);
        t = nearestOnCurve(*out, p, std::min(1.0, double(k) / D));
        deviation = std::max(deviation, out->PointAt(t).DistanceTo(p));
    }
    return out;
}

std::unique_ptr<ON_NurbsSurface> rebuildSurface(const ON_Surface& s, int uPoints, int vPoints, int uDegree, int vDegree,
                                                double& deviation, std::string& why)
{
    deviation = 0;
    for (int d : {uDegree, vDegree})
        if (d < 1 || d > 11) {
            why = "The degree must be between 1 and 11.";
            return nullptr;
        }
    if (uPoints < uDegree + 1 || vPoints < vDegree + 1) {
        why = "There must be at least degree + 1 points in each direction.";
        return nullptr;
    }
    const int pts[2] = {uPoints, vPoints}, deg[2] = {uDegree, vDegree};
    Space sp[2];
    std::vector<double> ts[2];
    Matrix B[2];
    bool closedDir[2] = {false, false};
    for (int dir = 0; dir < 2; ++dir) {
        const ON_Interval dom = s.Domain(dir);
        const bool closed = closedDir[dir] = s.IsClosed(dir);
        if (!makeSpace(sp[dir], pts[dir], deg[dir], closed, dom)) {
            why = "The surface could not be made with those settings.";
            return nullptr;
        }
        const int K = std::max(40, 8 * pts[dir]);
        for (int k = 0; k < K; ++k) ts[dir].push_back(dom.ParameterAt(closed ? double(k) / K : double(k) / (K - 1)));
        B[dir] = basisMatrix(sp[dir], ts[dir]);
    }
    const size_t Ku = ts[0].size(), Kv = ts[1].size();
    std::vector<std::vector<ON_3dPoint>> Q(Ku, std::vector<ON_3dPoint>(Kv));
    for (size_t i = 0; i < Ku; ++i)
        for (size_t j = 0; j < Kv; ++j) Q[i][j] = s.PointAt(ts[0][i], ts[1][j]);
    // The normal at each side the original has shrunk to a point (0 south, 1 east, 2 north, 3 west),
    // when the surface is smooth there (the same all round, as at a sphere's pole; not at a cone's tip).
    std::optional<ON_3dVector> poleNormal[4];
    for (int side = 0; side < 4; ++side) {
        if (!s.IsSingular(side)) continue;
        const ON_Interval du = s.Domain(0), dv = s.Domain(1);
        std::vector<ON_3dVector> ns;
        for (int k = 0; k < 16; ++k) {
            const double a = (k + 0.5) / 16, in = 1e-5;
            const double u = side == 1 ? du.ParameterAt(1 - in) : side == 3 ? du.ParameterAt(in) : du.ParameterAt(a);
            const double v = side == 0 ? dv.ParameterAt(in) : side == 2 ? dv.ParameterAt(1 - in) : dv.ParameterAt(a);
            ON_3dVector n = s.NormalAt(u, v);
            if (!n.Unitize()) break;
            ns.push_back(n);
        }
        if (ns.size() != 16) continue;
        ON_3dVector sum = ON_3dVector::ZeroVector;
        for (const auto& n : ns) sum += n;
        if (!sum.Unitize()) continue;
        bool smooth = true;
        for (const auto& n : ns) smooth = smooth && n * sum > std::cos(ON_PI / 180);
        if (smooth) poleNormal[side] = sum;
    }
    // One direction's points from samples along it: periodic when closed, else ends fixed (and held
    // in a smooth pole's plane next to it).
    auto fitRow = [&](int dir, const std::vector<ON_3dPoint>& q, std::vector<ON_3dPoint>& out) {
        if (!closedDir[dir]) {
            const auto& a = poleNormal[dir == 0 ? 3 : 0];
            const auto& b = poleNormal[dir == 0 ? 1 : 2];
            return fitOpenRow(B[dir], q, a ? &*a : nullptr, b ? &*b : nullptr, out);
        }
        std::vector<std::vector<double>> cols(3, std::vector<double>(q.size()));
        for (size_t k = 0; k < q.size(); ++k) cols[0][k] = q[k].x, cols[1][k] = q[k].y, cols[2][k] = q[k].z;
        if (!leastSquares(B[dir], cols)) return false;
        out.clear();
        for (size_t i = 0; i < cols[0].size(); ++i) out.emplace_back(cols[0][i], cols[1][i], cols[2][i]);
        return true;
    };
    // Along u for each sampled v, then along v for each new u row. (A fit reproduces points lying in
    // one plane exactly, so a row held in a pole's plane by one pass stays in it through the other.)
    std::vector<std::vector<ON_3dPoint>> R(static_cast<size_t>(uPoints), std::vector<ON_3dPoint>(Kv));
    std::vector<ON_3dPoint> q, row;
    for (size_t j = 0; j < Kv; ++j) {
        q.clear();
        for (size_t i = 0; i < Ku; ++i) q.push_back(Q[i][j]);
        if (!fitRow(0, q, row)) {
            why = "The surface could not be fitted.";
            return nullptr;
        }
        for (int i = 0; i < uPoints; ++i) R[size_t(i)][j] = row[size_t(i)];
    }
    std::vector<std::vector<ON_3dPoint>> C(static_cast<size_t>(uPoints), std::vector<ON_3dPoint>(static_cast<size_t>(vPoints)));
    for (int i = 0; i < uPoints; ++i) {
        if (!fitRow(1, R[size_t(i)], row)) {
            why = "The surface could not be fitted.";
            return nullptr;
        }
        for (int j = 0; j < vPoints; ++j) C[size_t(i)][size_t(j)] = row[size_t(j)];
    }
    // A side the original has shrunk to a point (a sphere's pole) stays exactly that point,
    // so a closed surface stays closed.
    for (int side = 0; side < 4; ++side) {
        if (!s.IsSingular(side)) continue;
        const ON_Interval du = s.Domain(0), dv = s.Domain(1);
        const ON_3dPoint pole = side == 0 ? s.PointAt(du.Mid(), dv.Min()) : side == 1 ? s.PointAt(du.Max(), dv.Mid())
                              : side == 2 ? s.PointAt(du.Mid(), dv.Max()) : s.PointAt(du.Min(), dv.Mid());
        if (side == 0 || side == 2) {
            if (closedDir[1]) continue;
            for (auto& row : C) row[side == 0 ? 0 : size_t(vPoints - 1)] = pole;
        } else {
            if (closedDir[0]) continue;
            for (auto& p : C[side == 3 ? 0 : size_t(uPoints - 1)]) p = pole;
        }
    }
    const ON_NurbsCurve &cu = sp[0].proto, &cv = sp[1].proto;
    auto out = std::make_unique<ON_NurbsSurface>(3, false, cu.Order(), cv.Order(), cu.CVCount(), cv.CVCount());
    for (int k = 0; k < cu.KnotCount(); ++k) out->SetKnot(0, k, cu.Knot(k));
    for (int k = 0; k < cv.KnotCount(); ++k) out->SetKnot(1, k, cv.Knot(k));
    for (int i = 0; i < cu.CVCount(); ++i)
        for (int j = 0; j < cv.CVCount(); ++j) out->SetCV(i, j, C[size_t(i % uPoints)][size_t(j % vPoints)]);
    // Deviation: the original between the samples, each to its nearest point on the result.
    const ON_Interval du = s.Domain(0), dv = s.Domain(1);
    const int D = 3 * std::max(uPoints, vPoints) + 20;
    for (int i = 0; i <= D; ++i)
        for (int j = 0; j <= D; ++j) {
            double u = du.ParameterAt(double(i) / D), v = dv.ParameterAt(double(j) / D);
            const ON_3dPoint p = s.PointAt(u, v);
            nearestOnSurfaceFrom(*out, p, u, v);
            deviation = std::max(deviation, out->PointAt(u, v).DistanceTo(p));
        }
    return out;
}

std::unique_ptr<ON_Brep> rebuildFace(const ON_Brep& b, int uPoints, int vPoints, int uDegree, int vDegree, double tol,
                                     double& deviation, std::string& why)
{
    if (b.m_F.Count() != 1) {
        why = "A polysurface cannot be rebuilt as a whole; take its faces out first (ExtractSrf).";
        return nullptr;
    }
    const ON_BrepFace& f = b.m_F[0];
    auto s = rebuildSurface(*f.SurfaceOf(), uPoints, vPoints, uDegree, vDegree, deviation, why);
    if (!s) return nullptr;
    if (b.FaceIsSurface(0)) {
        std::unique_ptr<ON_Brep> r(ON_Brep::New());
        ON_Surface* raw = s.release();
        if (!r->Create(raw)) {
            delete raw;
            why = "The rebuilt surface is not valid.";
            return nullptr;
        }
        if (f.m_bRev) r->Flip();
        return r;
    }
    auto r = replaceSurface(b, std::move(s), tol);
    if (!r || !r->IsValid()) {
        why = "The trimmed surface could not be rebuilt.";
        return nullptr;
    }
    return r;
}

double nearestOnSurfaceSeeded(const ON_Surface& s, const ON_3dPoint& p, double& u, double& v)
{
    return nearestOnSurfaceNear(s, p, u, v);  // damped: no overshoot far from a curved surface
}

std::unique_ptr<ON_NurbsSurface> fitSurfaceToGrid(const std::vector<double>& us, const std::vector<double>& vs,
                                                  const std::vector<std::vector<ON_3dPoint>>& Q, int uPoints, int vPoints,
                                                  int degree)
{
    Space sp[2];
    if (!makeSpace(sp[0], uPoints, degree, false, ON_Interval(us.front(), us.back()))) return nullptr;
    if (!makeSpace(sp[1], vPoints, degree, false, ON_Interval(vs.front(), vs.back()))) return nullptr;
    const Matrix Bu = basisMatrix(sp[0], us), Bv = basisMatrix(sp[1], vs);
    std::vector<std::vector<ON_3dPoint>> R(static_cast<size_t>(uPoints), std::vector<ON_3dPoint>(vs.size()));
    for (size_t j = 0; j < vs.size(); ++j) {
        std::vector<std::vector<double>> cols(3, std::vector<double>(us.size()));
        for (size_t i = 0; i < us.size(); ++i) cols[0][i] = Q[i][j].x, cols[1][i] = Q[i][j].y, cols[2][i] = Q[i][j].z;
        if (!leastSquares(Bu, cols)) return nullptr;
        for (int i = 0; i < uPoints; ++i) R[size_t(i)][j] = ON_3dPoint(cols[0][size_t(i)], cols[1][size_t(i)], cols[2][size_t(i)]);
    }
    auto out = std::make_unique<ON_NurbsSurface>(3, false, degree + 1, degree + 1, uPoints, vPoints);
    for (int k = 0; k < sp[0].proto.KnotCount(); ++k) out->SetKnot(0, k, sp[0].proto.Knot(k));
    for (int k = 0; k < sp[1].proto.KnotCount(); ++k) out->SetKnot(1, k, sp[1].proto.Knot(k));
    for (int i = 0; i < uPoints; ++i) {
        std::vector<std::vector<double>> cols(3, std::vector<double>(vs.size()));
        for (size_t j = 0; j < vs.size(); ++j) cols[0][j] = R[size_t(i)][j].x, cols[1][j] = R[size_t(i)][j].y, cols[2][j] = R[size_t(i)][j].z;
        if (!leastSquares(Bv, cols)) return nullptr;
        for (int j = 0; j < vPoints; ++j) out->SetCV(i, j, ON_3dPoint(cols[0][size_t(j)], cols[1][size_t(j)], cols[2][size_t(j)]));
    }
    return out;
}

std::unique_ptr<ON_NurbsCurve> fitCurveToSamples(const std::vector<double>& ts, const std::vector<ON_3dPoint>& pts, int points,
                                                 int degree)
{
    Space sp;
    if (!makeSpace(sp, points, degree, false, ON_Interval(ts.front(), ts.back()))) return nullptr;
    const Matrix B = basisMatrix(sp, ts);
    std::vector<std::vector<double>> cols(3, std::vector<double>(pts.size()));
    for (size_t k = 0; k < pts.size(); ++k) cols[0][k] = pts[k].x, cols[1][k] = pts[k].y, cols[2][k] = pts[k].z;
    if (!leastSquares(B, cols)) return nullptr;
    auto out = std::make_unique<ON_NurbsCurve>(sp.proto);
    for (int i = 0; i < points; ++i) out->SetCV(i, ON_3dPoint(cols[0][size_t(i)], cols[1][size_t(i)], cols[2][size_t(i)]));
    return out;
}

std::unique_ptr<ON_NurbsCurve> fitCurveToSamplesWithBreaks(const std::vector<double>& ts, const std::vector<ON_3dPoint>& pts,
                                                           const std::vector<double>& breaks, int degree)
{
    Space sp;
    if (!makeSpaceFromBreaks(sp, breaks, degree)) return nullptr;
    const Matrix B = basisMatrix(sp, ts);
    std::vector<std::vector<double>> cols(3, std::vector<double>(pts.size()));
    for (size_t k = 0; k < pts.size(); ++k) cols[0][k] = pts[k].x, cols[1][k] = pts[k].y, cols[2][k] = pts[k].z;
    if (!leastSquares(B, cols)) return nullptr;
    auto out = std::make_unique<ON_NurbsCurve>(sp.proto);
    for (int i = 0; i < sp.unique; ++i) out->SetCV(i, ON_3dPoint(cols[0][size_t(i)], cols[1][size_t(i)], cols[2][size_t(i)]));
    return out;
}

std::unique_ptr<ON_NurbsSurface> fitSurfaceToGridWithBreaks(const std::vector<double>& us, const std::vector<double>& vs,
                                                            const std::vector<std::vector<ON_3dPoint>>& Q,
                                                            const std::vector<double>& breaksU, const std::vector<double>& breaksV,
                                                            int degree)
{
    return fitSurfaceToGridWithBreaks(us, vs, Q, breaksU, breaksV, degree, degree, false);
}

std::unique_ptr<ON_NurbsSurface> fitSurfaceToGridWithBreaks(const std::vector<double>& us, const std::vector<double>& vs,
                                                            const std::vector<std::vector<ON_3dPoint>>& Q,
                                                            const std::vector<double>& breaksU, const std::vector<double>& breaksV,
                                                            int uDegree, int vDegree, bool keepEnds)
{
    Space sp[2];
    if (!makeSpaceFromBreaks(sp[0], breaksU, uDegree) || !makeSpaceFromBreaks(sp[1], breaksV, vDegree)) return nullptr;
    const int uPoints = sp[0].unique, vPoints = sp[1].unique;
    const Matrix Bu = basisMatrix(sp[0], us), Bv = basisMatrix(sp[1], vs);
    std::vector<std::vector<ON_3dPoint>> R(static_cast<size_t>(uPoints), std::vector<ON_3dPoint>(vs.size()));
    for (size_t j = 0; j < vs.size(); ++j) {
        std::vector<std::vector<double>> cols(3, std::vector<double>(us.size()));
        if (keepEnds) {
            std::vector<ON_3dPoint> q, row;
            for (size_t i = 0; i < us.size(); ++i) q.push_back(Q[i][j]);
            if (!fitOpenRow(Bu, q, nullptr, nullptr, row)) return nullptr;
            for (int i = 0; i < uPoints; ++i) R[size_t(i)][j] = row[size_t(i)];
            continue;
        }
        for (size_t i = 0; i < us.size(); ++i) cols[0][i] = Q[i][j].x, cols[1][i] = Q[i][j].y, cols[2][i] = Q[i][j].z;
        if (!leastSquares(Bu, cols)) return nullptr;
        for (int i = 0; i < uPoints; ++i) R[size_t(i)][j] = ON_3dPoint(cols[0][size_t(i)], cols[1][size_t(i)], cols[2][size_t(i)]);
    }
    auto out = std::make_unique<ON_NurbsSurface>(3, false, uDegree + 1, vDegree + 1, uPoints, vPoints);
    for (int k = 0; k < sp[0].proto.KnotCount(); ++k) out->SetKnot(0, k, sp[0].proto.Knot(k));
    for (int k = 0; k < sp[1].proto.KnotCount(); ++k) out->SetKnot(1, k, sp[1].proto.Knot(k));
    for (int i = 0; i < uPoints; ++i) {
        std::vector<std::vector<double>> cols(3, std::vector<double>(vs.size()));
        if (keepEnds) {
            std::vector<ON_3dPoint> row;
            if (!fitOpenRow(Bv, R[size_t(i)], nullptr, nullptr, row)) return nullptr;
            for (int j = 0; j < vPoints; ++j) out->SetCV(i, j, row[size_t(j)]);
            continue;
        }
        for (size_t j = 0; j < vs.size(); ++j) cols[0][j] = R[size_t(i)][j].x, cols[1][j] = R[size_t(i)][j].y, cols[2][j] = R[size_t(i)][j].z;
        if (!leastSquares(Bv, cols)) return nullptr;
        for (int j = 0; j < vPoints; ++j) out->SetCV(i, j, ON_3dPoint(cols[0][size_t(j)], cols[1][size_t(j)], cols[2][size_t(j)]));
    }
    return out;
}

std::unique_ptr<ON_NurbsSurface> rebuildSurfaceDirection(const ON_NurbsSurface& n, int dir, int points, std::string& why)
{
    const int degree = n.Degree(dir), other = 1 - dir;
    if (points < degree + 1) {
        why = "There must be at least degree + 1 points (" + std::to_string(degree + 1) + " for degree " + std::to_string(degree) + ").";
        return nullptr;
    }
    const ON_Interval dom = n.Domain(dir);
    const bool closed = n.IsClosed(dir);
    // The old direction as a space of its own (its knots as they are, no wrap-round).
    Space old;
    old.unique = n.CVCount(dir);
    if (!old.proto.Create(3, false, n.Order(dir), n.CVCount(dir))) {
        why = "The surface could not be read.";
        return nullptr;
    }
    for (int k = 0; k < n.KnotCount(dir); ++k) old.proto.m_knot[k] = n.Knot(dir, k);
    Space sp;
    if (!makeSpace(sp, points, degree, closed, dom)) {
        why = "The surface could not be made with those settings.";
        return nullptr;
    }
    // Samples along the direction (several per new span), each a row of all the numbers across it.
    const int K = std::max({60, 10 * points, 6 * n.CVCount(dir)});
    std::vector<double> ts;
    for (int k = 0; k < K; ++k) ts.push_back(dom.ParameterAt(closed ? double(k) / K : double(k) / (K - 1)));
    const Matrix Bold = basisMatrix(old, ts), B = basisMatrix(sp, ts);
    const int across = n.CVCount(other), size = n.CVSize(), width = across * size;
    auto cvAt = [&](int i, int j) { return dir == 0 ? n.CV(i, j) : n.CV(j, i); };
    std::vector<std::vector<double>> cols(size_t(width), std::vector<double>(size_t(K), 0.0));
    for (int k = 0; k < K; ++k)
        for (int i = 0; i < n.CVCount(dir); ++i) {
            const double w = Bold[size_t(k)][size_t(i)];
            if (w == 0) continue;
            for (int j = 0; j < across; ++j) {
                const double* cv = cvAt(i, j);
                for (int c = 0; c < size; ++c) cols[size_t(j * size + c)][size_t(k)] += w * cv[c];
            }
        }
    std::vector<std::vector<double>> rows(size_t(points), std::vector<double>(size_t(width), 0.0));
    if (closed) {
        if (!leastSquares(B, cols)) {
            why = "The surface could not be fitted.";
            return nullptr;
        }
        for (int i = 0; i < points; ++i)
            for (int c = 0; c < width; ++c) rows[size_t(i)][size_t(c)] = cols[size_t(c)][size_t(i)];
    } else {
        // Ends kept: the first and last rows are the surface's own edges there.
        std::vector<double> firstRow(static_cast<size_t>(width)), lastRow(static_cast<size_t>(width));
        for (int c = 0; c < width; ++c) {
            firstRow[size_t(c)] = cols[size_t(c)][0];
            lastRow[size_t(c)] = cols[size_t(c)][size_t(K - 1)];
        }
        if (points == 2) {
            rows[0] = firstRow, rows[1] = lastRow;
        } else {
            Matrix A(size_t(K), std::vector<double>(size_t(points - 2), 0.0));
            for (int k = 0; k < K; ++k)
                for (int i = 1; i + 1 < points; ++i) A[size_t(k)][size_t(i - 1)] = B[size_t(k)][size_t(i)];
            for (int c = 0; c < width; ++c)
                for (int k = 0; k < K; ++k)
                    cols[size_t(c)][size_t(k)] -= B[size_t(k)][0] * firstRow[size_t(c)] + B[size_t(k)][size_t(points - 1)] * lastRow[size_t(c)];
            if (!leastSquares(A, cols)) {
                why = "The surface could not be fitted.";
                return nullptr;
            }
            rows[0] = firstRow;
            rows[size_t(points - 1)] = lastRow;
            for (int i = 1; i + 1 < points; ++i)
                for (int c = 0; c < width; ++c) rows[size_t(i)][size_t(c)] = cols[size_t(c)][size_t(i - 1)];
        }
    }
    const ON_NurbsCurve& cu = sp.proto;
    const int newCount = cu.CVCount();
    auto out = std::make_unique<ON_NurbsSurface>(n.Dimension(), n.IsRational(), dir == 0 ? cu.Order() : n.Order(0),
                                                 dir == 1 ? cu.Order() : n.Order(1), dir == 0 ? newCount : n.CVCount(0),
                                                 dir == 1 ? newCount : n.CVCount(1));
    for (int k = 0; k < cu.KnotCount(); ++k) out->SetKnot(dir, k, cu.Knot(k));
    for (int k = 0; k < n.KnotCount(other); ++k) out->SetKnot(other, k, n.Knot(other, k));
    for (int i = 0; i < newCount; ++i)
        for (int j = 0; j < across; ++j) {
            const double* from = rows[size_t(i % points)].data() + size_t(j * size);
            double* to = dir == 0 ? out->CV(i, j) : out->CV(j, i);
            std::copy(from, from + size, to);
        }
    if (!out->IsValid()) {
        why = "The rebuilt surface is not valid.";
        return nullptr;
    }
    return out;
}

}  // namespace dn
