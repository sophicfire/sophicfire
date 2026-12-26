// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PatchDrape.h"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <limits>

#include "core/CrvOnSrf.h"
#include "core/CurveMath.h"
#include "core/CurveTools.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"

namespace dn {

double GrayImage::sample(double u, double v) const
{
    if (width <= 0 || height <= 0 || values.size() < size_t(width) * size_t(height)) return 0;
    const double x = std::clamp(u, 0.0, 1.0) * width - 0.5, y = (1 - std::clamp(v, 0.0, 1.0)) * height - 0.5;
    const int x0 = std::clamp(int(std::floor(x)), 0, width - 1), y0 = std::clamp(int(std::floor(y)), 0, height - 1);
    const int x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
    const double fx = std::clamp(x - x0, 0.0, 1.0), fy = std::clamp(y - y0, 0.0, 1.0);
    const double top = at(x0, y0) * (1 - fx) + at(x1, y0) * fx, bottom = at(x0, y1) * (1 - fx) + at(x1, y1) * fx;
    return top * (1 - fy) + bottom * fy;
}

namespace {

// --- B-spline helpers (full knot vectors: cvCount + degree + 1 knots) ------------------------------------------------

std::vector<double> clampedUniform(int degree, int cvCount, double t0, double t1)
{
    std::vector<double> k;
    const int spans = cvCount - degree;
    for (int i = 0; i <= degree; ++i) k.push_back(t0);
    for (int i = 1; i < spans; ++i) k.push_back(t0 + (t1 - t0) * i / spans);
    for (int i = 0; i <= degree; ++i) k.push_back(t1);
    return k;
}

int findSpan(const std::vector<double>& k, int degree, int cvCount, double t)
{
    if (t >= k[size_t(cvCount)]) return cvCount - 1;
    if (t <= k[size_t(degree)]) return degree;
    int lo = degree, hi = cvCount;
    while (hi - lo > 1) {
        const int mid = (lo + hi) / 2;
        (t < k[size_t(mid)] ? hi : lo) = mid;
    }
    return lo;
}

// The degree + 1 basis functions not zero at t (those of control points span - degree .. span).
void basis(const std::vector<double>& k, int degree, int span, double t, double* N)
{
    double left[8], right[8];
    N[0] = 1;
    for (int j = 1; j <= degree; ++j) {
        left[j] = t - k[size_t(span + 1 - j)];
        right[j] = k[size_t(span + j)] - t;
        double saved = 0;
        for (int r = 0; r < j; ++r) {
            const double den = right[r + 1] + left[j - r];
            const double tmp = den != 0 ? N[r] / den : 0;
            N[r] = saved + right[r + 1] * tmp;
            saved = left[j - r] * tmp;
        }
        N[j] = saved;
    }
}

// Solves A x = B (A n x n, B n x m) by elimination with partial pivoting; false when A is singular.
bool solveDense(std::vector<std::vector<double>> A, std::vector<std::vector<double>>& B)
{
    const size_t n = A.size();
    for (size_t c = 0; c < n; ++c) {
        size_t piv = c;
        for (size_t r = c + 1; r < n; ++r)
            if (std::abs(A[r][c]) > std::abs(A[piv][c])) piv = r;
        if (std::abs(A[piv][c]) < 1e-14) return false;
        std::swap(A[c], A[piv]);
        std::swap(B[c], B[piv]);
        for (size_t r = c + 1; r < n; ++r) {
            const double f = A[r][c] / A[c][c];
            if (f == 0) continue;
            for (size_t j = c; j < n; ++j) A[r][j] -= f * A[c][j];
            for (size_t j = 0; j < B[r].size(); ++j) B[r][j] -= f * B[c][j];
        }
    }
    for (size_t c = n; c-- > 0;) {
        for (size_t j = 0; j < B[c].size(); ++j) {
            double s = B[c][j];
            for (size_t k = c + 1; k < n; ++k) s -= A[c][k] * B[k][j];
            B[c][j] = s / A[c][c];
        }
    }
    return true;
}

// A non-rational surface from full knot vectors and control points cv[i][j] (i along u).
std::unique_ptr<ON_NurbsSurface> makeSurface(int du, int dv, const std::vector<double>& ku, const std::vector<double>& kv,
                                             const std::vector<std::vector<ON_3dPoint>>& cv)
{
    const int nu = int(cv.size()), nv = nu ? int(cv[0].size()) : 0;
    auto s = std::make_unique<ON_NurbsSurface>(3, false, du + 1, dv + 1, nu, nv);
    for (int i = 0; i < s->KnotCount(0); ++i) s->SetKnot(0, i, ku[size_t(i + 1)]);
    for (int i = 0; i < s->KnotCount(1); ++i) s->SetKnot(1, i, kv[size_t(i + 1)]);
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) s->SetCV(i, j, cv[size_t(i)][size_t(j)]);
    return s->IsValid() ? std::move(s) : nullptr;
}

// Parameters for interpolating rows of points: the chord lengths along each row averaged over the rows (0..1);
// empty when every row has two points at the same place.
std::vector<double> averagedChords(const std::vector<std::vector<ON_3dPoint>>& rows)
{
    const size_t n = rows[0].size();
    std::vector<double> t(n, 0);
    int used = 0;
    for (const auto& r : rows) {
        double total = 0;
        for (size_t i = 1; i < n; ++i) total += r[i].DistanceTo(r[i - 1]);
        if (total <= 1e-12) continue;
        double run = 0;
        for (size_t i = 1; i < n; ++i) {
            run += r[i].DistanceTo(r[i - 1]);
            t[i] += run / total;
        }
        ++used;
    }
    if (!used) return {};
    for (auto& x : t) x /= used;
    t.back() = 1;
    for (size_t i = 1; i < n; ++i)
        if (t[i] <= t[i - 1] + 1e-12) return {};
    return t;
}

// Knots by averaging the parameters (de Boor), so each span holds points to interpolate.
std::vector<double> averagedKnots(const std::vector<double>& t, int degree)
{
    const int n = int(t.size());
    std::vector<double> k(size_t(n + degree + 1), 0);
    for (int i = 0; i <= degree; ++i) k[size_t(n + i)] = 1;
    for (int j = 1; j < n - degree; ++j) {
        double s = 0;
        for (int i = j; i < j + degree; ++i) s += t[size_t(i)];
        k[size_t(j + degree)] = s / degree;
    }
    return k;
}

// Control points of curves through rows of points at the same parameters: one curve per row.
bool interpolateRows(std::vector<std::vector<ON_3dPoint>>& rows, const std::vector<double>& t, const std::vector<double>& k,
                     int degree)
{
    const int n = int(t.size());
    std::vector<std::vector<double>> A(size_t(n), std::vector<double>(size_t(n), 0));
    for (int r = 0; r < n; ++r) {
        const int span = findSpan(k, degree, n, t[size_t(r)]);
        double N[8];
        basis(k, degree, span, t[size_t(r)], N);
        for (int j = 0; j <= degree; ++j) A[size_t(r)][size_t(span - degree + j)] = N[j];
    }
    std::vector<std::vector<double>> B(size_t(n), std::vector<double>(rows.size() * 3));
    for (int r = 0; r < n; ++r)
        for (size_t row = 0; row < rows.size(); ++row)
            for (int c = 0; c < 3; ++c) B[size_t(r)][row * 3 + size_t(c)] = rows[row][size_t(r)][c];
    if (!solveDense(A, B)) return false;
    for (int r = 0; r < n; ++r)
        for (size_t row = 0; row < rows.size(); ++row)
            rows[row][size_t(r)] = ON_3dPoint(B[size_t(r)][row * 3], B[size_t(r)][row * 3 + 1], B[size_t(r)][row * 3 + 2]);
    return true;
}

// A surface through grid[row][column] (u along a row) with degrees du, dv; null when it cannot be made.
std::unique_ptr<ON_NurbsSurface> interpolateGrid(const std::vector<std::vector<ON_3dPoint>>& grid, int du, int dv)
{
    const size_t nr = grid.size(), nc = nr ? grid[0].size() : 0;
    if (nr < 2 || nc < 2) return nullptr;
    du = std::clamp(du, 1, int(nc) - 1), dv = std::clamp(dv, 1, int(nr) - 1);
    const auto tu = averagedChords(grid);
    std::vector<std::vector<ON_3dPoint>> cols(nc, std::vector<ON_3dPoint>(nr));
    for (size_t r = 0; r < nr; ++r)
        for (size_t c = 0; c < nc; ++c) cols[c][r] = grid[r][c];
    const auto tv = averagedChords(cols);
    if (tu.empty() || tv.empty()) return nullptr;
    const auto ku = averagedKnots(tu, du), kv = averagedKnots(tv, dv);
    auto rows = grid;
    if (!interpolateRows(rows, tu, ku, du)) return nullptr;  // rows[r][i]: control points along u for row r
    std::vector<std::vector<ON_3dPoint>> across(nc, std::vector<ON_3dPoint>(nr));
    for (size_t r = 0; r < nr; ++r)
        for (size_t c = 0; c < nc; ++c) across[c][r] = rows[r][c];
    if (!interpolateRows(across, tv, kv, dv)) return nullptr;  // across[i][j]: the control points
    return makeSurface(du, dv, ku, kv, across);
}

// Points along a curve, `n` of them evenly in its parameter (a closed curve's start not repeated).
std::vector<ON_3dPoint> samplesOf(const ON_Curve& c, int n)
{
    std::vector<ON_3dPoint> out;
    const bool closed = c.IsClosed();
    const ON_Interval d = c.Domain();
    for (int i = 0; i < n; ++i) out.push_back(c.PointAt(d.ParameterAt(closed ? double(i) / n : double(i) / (n - 1))));
    return out;
}

int sampleCount(const ON_Curve& c)
{
    const int spans = std::max(1, c.SpanCount());
    return std::clamp(spans * 12, 64, 400);
}

// --- Banded symmetric positive definite systems (Patch) --------------------------------------------------------------

struct Banded {
    int n = 0, bw = 0;
    std::vector<double> a;  // a[r * (bw + 1) + (r - c)] for c <= r, r - c <= bw
    Banded(int n_, int bw_) : n(n_), bw(bw_), a(size_t(n_) * size_t(bw_ + 1), 0) {}
    double& at(int r, int c) { return a[size_t(r) * size_t(bw + 1) + size_t(r - c)]; }
    void add(int r, int c, double v)
    {
        if (c > r) std::swap(r, c);
        at(r, c) += v;
    }
    // Cholesky in place; false when not positive definite.
    bool factor()
    {
        for (int j = 0; j < n; ++j) {
            double d = at(j, j);
            for (int k = std::max(0, j - bw); k < j; ++k) d -= at(j, k) * at(j, k);
            if (d <= 0) return false;
            d = std::sqrt(d);
            at(j, j) = d;
            for (int i = j + 1; i <= std::min(n - 1, j + bw); ++i) {
                double s = at(i, j);
                for (int k = std::max(0, i - bw); k < j; ++k) s -= at(i, k) * at(j, k);
                at(i, j) = s / d;
            }
        }
        return true;
    }
    void solve(std::vector<double>& x)
    {
        for (int i = 0; i < n; ++i) {
            double s = x[size_t(i)];
            for (int k = std::max(0, i - bw); k < i; ++k) s -= at(i, k) * x[size_t(k)];
            x[size_t(i)] = s / at(i, i);
        }
        for (int i = n - 1; i >= 0; --i) {
            double s = x[size_t(i)];
            for (int k = i + 1; k <= std::min(n - 1, i + bw); ++k) s -= at(k, i) * x[size_t(k)];
            x[size_t(i)] = s / at(i, i);
        }
    }
};

double signedArea(const std::vector<ON_2dPoint>& p)
{
    double a = 0;
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_2dPoint &q = p[i], &r = p[(i + 1) % p.size()];
        a += q.x * r.y - r.x * q.y;
    }
    return a / 2;
}

// The curve's control points in the plane's coordinates (x, y), as a 2D curve (homogeneous weights kept).
std::unique_ptr<ON_NurbsCurve> flatten(const ON_Curve& c, const ON_Plane& plane)
{
    ON_NurbsCurve n;
    if (!c.GetNurbForm(n)) return nullptr;
    auto out = std::make_unique<ON_NurbsCurve>(2, n.IsRational(), n.Order(), n.CVCount());
    for (int i = 0; i < n.KnotCount(); ++i) out->SetKnot(i, n.Knot(i));
    for (int i = 0; i < n.CVCount(); ++i) {
        ON_4dPoint h;
        n.GetCV(i, h);
        const double w = n.IsRational() ? h.w : 1;
        const ON_3dPoint p(h.x / w, h.y / w, h.z / w);
        const ON_3dVector d = p - plane.origin;
        if (n.IsRational()) out->SetCV(i, ON_4dPoint((d * plane.xaxis) * w, (d * plane.yaxis) * w, 0, w));
        else out->SetCV(i, ON_3dPoint(d * plane.xaxis, d * plane.yaxis, 0));
    }
    return out;
}

// A face of `srf` trimmed by one closed 2D curve (counterclockwise) whose edge is fitted on the surface.
std::unique_ptr<ON_Brep> trimmedFace(std::unique_ptr<ON_NurbsSurface> srf, std::unique_ptr<ON_NurbsCurve> loop2d, double tol)
{
    auto b = std::make_unique<ON_Brep>();
    const ON_Surface* s = srf.get();
    const ON_Curve* c2 = loop2d.get();
    const ON_Interval d = c2->Domain();
    auto edge = fitCurveOnSurface(
        *s,
        [c2](double t, ON_2dPoint& uv) {
            const ON_3dPoint p = c2->PointAt(t);
            uv.Set(p.x, p.y);
            return true;
        },
        {d.Min(), d.Max()}, true, tol);
    if (!edge) return nullptr;
    const int si = b->AddSurface(srf.release());
    const int fi = b->NewFace(si).m_face_index;
    const int li = b->NewLoop(ON_BrepLoop::outer, b->m_F[fi]).m_loop_index;
    const int c3i = b->AddEdgeCurve(edge.release());
    const int c2i = b->AddTrimCurve(loop2d.release());
    const int vi = b->NewVertex(b->m_C3[c3i]->PointAtStart(), 0.0).m_vertex_index;
    ON_BrepEdge& e = b->NewEdge(b->m_V[vi], b->m_V[vi], c3i);
    e.m_tolerance = tol;
    ON_BrepTrim& t = b->NewTrim(e, false, b->m_L[li], c2i);
    t.m_type = ON_BrepTrim::boundary;
    t.m_tolerance[0] = t.m_tolerance[1] = 0;
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags(false);
    if (!b->IsValid()) return nullptr;
    return b;
}

}  // namespace

// --- Patch -----------------------------------------------------------------------------------------------------------

PatchResult patchSurface(const PatchInput& in, const PatchOptions& o, const ON_3dVector& up, double tol)
{
    PatchResult r;
    struct Sample {
        ON_3dPoint p;
        double w = 1;
        bool check = true;  // an input (not a tangency guide): its distance counts in the deviation
    };
    std::vector<Sample> samples;
    std::vector<ON_3dPoint> boundary;  // what the plane is fitted to
    // The outer loop: the closed curve (after joining curves and edges) spreading widest.
    std::vector<std::unique_ptr<ON_Curve>> pieces;
    for (const ON_Curve* c : in.curves)
        if (c) pieces.emplace_back(c->DuplicateCurve());
    for (const ON_Curve* c : in.edges)
        if (c) pieces.emplace_back(c->DuplicateCurve());
    auto joined = joinAll(std::move(pieces), std::max(tol, 1e-6));
    const ON_Curve* outer = nullptr;
    double widest = 0;
    for (const auto& c : joined)
        if (c && c->IsClosed()) {
            const double size = c->BoundingBox().Diagonal().Length();
            if (size > widest) widest = size, outer = c.get();
        }
    for (const auto& c : joined) {
        if (!c) continue;
        for (const auto& p : samplesOf(*c, sampleCount(*c))) {
            samples.push_back({p, 1, true});
            if (!outer || c.get() == outer) boundary.push_back(p);
        }
    }
    for (const auto& p : in.points) {
        samples.push_back({p, 20, true});
        if (!outer) boundary.push_back(p);
    }
    if (samples.empty()) {
        r.why = "Nothing to patch: select curves, points or edges.";
        return r;
    }
    // The plane the inputs lie nearest.
    ON_3dPoint c = ON_3dPoint::Origin;
    for (const auto& p : boundary) c += p / double(boundary.size());
    double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, xz = 0;
    for (const auto& p : boundary) {
        const ON_3dVector v = p - c;
        xx += v.x * v.x, yy += v.y * v.y, zz += v.z * v.z, xy += v.x * v.y, yz += v.y * v.z, xz += v.x * v.z;
    }
    double e[3];
    ON_3dVector E[3];
    if (boundary.size() < 3 || !ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, xz, &e[0], E[0], &e[1], E[1], &e[2], E[2])) {
        r.why = "The inputs do not span an area.";
        return r;
    }
    int ord[3] = {0, 1, 2};
    std::sort(ord, ord + 3, [&](int i, int j) { return e[i] < e[j]; });
    if (std::sqrt(std::max(e[ord[1]], 0.0)) < 1e-6 * std::sqrt(std::max(e[ord[2]], 1e-300))) {
        r.why = "The inputs lie along a line: they span no area to patch.";
        return r;
    }
    ON_3dVector n = E[ord[0]], x = E[ord[2]];
    n.Unitize(), x.Unitize();
    if (n * up < 0) n = -n;
    ON_3dVector y = ON_CrossProduct(n, x);
    y.Unitize();
    const ON_Plane plane(c, x, y);
    auto local = [&](const ON_3dPoint& p) {
        const ON_3dVector v = p - c;
        return ON_3dPoint(v * plane.xaxis, v * plane.yaxis, v * plane.zaxis);
    };
    // AdjustTangency: guide points just past each edge, on the plane its face touches there.
    if (o.adjustTangency) {
        ON_BoundingBox all;
        for (const auto& s : samples) all.Set(s.p, true);
        const double reach = 0.04 * all.Diagonal().Length();
        for (size_t k = 0; k < in.edges.size(); ++k) {
            const ON_Curve* edge = in.edges[k];
            const ON_BrepFace* f = k < in.edgeFaces.size() ? in.edgeFaces[k] : nullptr;
            if (!edge || !f) continue;
            const ON_3dPoint mid = f->BoundingBox().Center();
            for (const auto& p : samplesOf(*edge, sampleCount(*edge))) {
                double u = 0, v = 0;
                nearestOnSurface(*f, p, u, v);
                ON_3dVector fn = f->NormalAt(u, v), tangent;
                const double t = closestParameter(*edge, p);
                tangent = edge->TangentAt(t);
                ON_3dVector out = ON_CrossProduct(fn, tangent);
                if (!out.Unitize()) continue;
                if (out * (p - mid) < 0) out = -out;
                samples.push_back({p + reach * out, 1, false});
            }
        }
    }
    // The grid's extent: the inputs in the plane, with a margin.
    ON_BoundingBox box;
    for (const auto& s : samples) box.Set(local(s.p), true);
    const double margin = 0.02 * std::hypot(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y);
    const double x0 = box.m_min.x - margin, x1 = box.m_max.x + margin, y0 = box.m_min.y - margin, y1 = box.m_max.y + margin;
    const int deg = 3, su = std::clamp(o.uSpans, 1, 100), sv = std::clamp(o.vSpans, 1, 100);
    const int nu = su + deg, nv = sv + deg, count = nu * nv;
    const auto ku = clampedUniform(deg, nu, x0, x1), kv = clampedUniform(deg, nv, y0, y1);
    // Least squares on the heights: sum w (S - z)^2 / sum w + lambda * bending energy.
    Banded A(count, 3 * nv + 3);
    std::vector<double> rhs(size_t(count), 0);
    double wsum = 0;
    for (const auto& s : samples) wsum += s.w;
    for (const auto& s : samples) {
        const ON_3dPoint q = local(s.p);
        const int iu = findSpan(ku, deg, nu, q.x), iv = findSpan(kv, deg, nv, q.y);
        double Nu[4], Nv[4];
        basis(ku, deg, iu, q.x, Nu);
        basis(kv, deg, iv, q.y, Nv);
        int idx[16];
        double val[16];
        for (int a = 0; a < 4; ++a)
            for (int bb = 0; bb < 4; ++bb) {
                idx[a * 4 + bb] = (iu - deg + a) * nv + (iv - deg + bb);
                val[a * 4 + bb] = Nu[a] * Nv[bb];
            }
        const double w = s.w / wsum;
        for (int p = 0; p < 16; ++p) {
            rhs[size_t(idx[p])] += w * val[p] * q.z;
            for (int qq = 0; qq <= p; ++qq) A.add(idx[p], idx[qq], w * val[p] * val[qq]);  // each pair once (lower half)
        }
    }
    // Bending: second differences of the heights over the control net, scaled as a thin plate's integral.
    const double hu = (x1 - x0) / su, hv = (y1 - y0) / sv, size = std::hypot(x1 - x0, y1 - y0);
    const double lambda = std::max(o.stiffness, 1e-6) * 1e-9 * size * size;
    auto addTerm = [&](const std::vector<std::pair<int, double>>& t, double weight) {
        for (size_t p = 0; p < t.size(); ++p)
            for (size_t q = 0; q <= p; ++q) {
                const double v = weight * t[p].second * t[q].second;
                if (p == q) A.add(t[p].first, t[q].first, v);
                else if (t[p].first == t[q].first) A.add(t[p].first, t[q].first, 2 * v);
                else A.add(t[p].first, t[q].first, v);
            }
    };
    auto id = [nv](int i, int j) { return i * nv + j; };
    const double cell = hu * hv;
    for (int i = 0; i < nu; ++i)
        for (int j = 0; j < nv; ++j) {
            if (i > 0 && i < nu - 1)
                addTerm({{id(i - 1, j), 1}, {id(i, j), -2}, {id(i + 1, j), 1}}, lambda * cell / (hu * hu * hu * hu));
            if (j > 0 && j < nv - 1)
                addTerm({{id(i, j - 1), 1}, {id(i, j), -2}, {id(i, j + 1), 1}}, lambda * cell / (hv * hv * hv * hv));
            if (i < nu - 1 && j < nv - 1)
                addTerm({{id(i, j), 1}, {id(i + 1, j), -1}, {id(i, j + 1), -1}, {id(i + 1, j + 1), 1}},
                        2 * lambda * cell / (hu * hu * hv * hv));
        }
    if (!A.factor()) {
        r.why = "The patch could not be solved for these inputs.";
        return r;
    }
    A.solve(rhs);
    // Control points over the plane at their Greville places, raised by the heights found.
    std::vector<std::vector<ON_3dPoint>> cv{size_t(nu), std::vector<ON_3dPoint>(size_t(nv))};
    for (int i = 0; i < nu; ++i) {
        const double gx = (ku[size_t(i + 1)] + ku[size_t(i + 2)] + ku[size_t(i + 3)]) / 3;
        for (int j = 0; j < nv; ++j) {
            const double gy = (kv[size_t(j + 1)] + kv[size_t(j + 2)] + kv[size_t(j + 3)]) / 3;
            cv[size_t(i)][size_t(j)] = plane.PointAt(gx, gy, rhs[size_t(id(i, j))]);
        }
    }
    auto srf = makeSurface(deg, deg, ku, kv, cv);
    if (!srf) {
        r.why = "The patch could not be made.";
        return r;
    }
    for (const auto& s : samples)
        if (s.check) {
            const ON_3dPoint q = local(s.p);
            r.deviation = std::max(r.deviation, srf->PointAt(q.x, q.y).DistanceTo(s.p));
        }
    if (o.autoTrim && outer) {
        auto loop = flatten(*outer, plane);
        if (loop) {
            std::vector<ON_2dPoint> poly;
            for (const auto& p : samplesOf(*loop, 128)) poly.emplace_back(p.x, p.y);
            if (signedArea(poly) < 0) loop->Reverse();
            const ON_NurbsSurface keep(*srf);
            if (auto b = trimmedFace(std::move(srf), std::move(loop), tol)) {
                r.brep = std::move(b);
                r.trimmed = true;
                return r;
            }
            srf = std::make_unique<ON_NurbsSurface>(keep);
        }
    }
    r.brep = std::make_unique<ON_Brep>();
    {
        ON_Surface* raw = srf.release();
        r.brep->Create(raw);
    }
    return r;
}

// --- Drape -----------------------------------------------------------------------------------------------------------

namespace {

// Triangles in a bounding volume tree, for the first hit along many rays (either side of a triangle).
struct RayTree {
    struct Tri {
        ON_3dPoint a, b, c;
    };
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1, first = 0, count = 0;
    };
    std::vector<Tri> tris;
    std::vector<int> order;
    std::vector<Node> nodes;

    explicit RayTree(std::vector<Tri> t) : tris(std::move(t))
    {
        order.resize(tris.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        if (!tris.empty()) build(0, int(tris.size()));
    }
    static ON_3dPoint mid(const Tri& t) { return (t.a + t.b + t.c) / 3; }
    int build(int first, int count)
    {
        Node n;
        n.first = first, n.count = count;
        for (int i = first; i < first + count; ++i) {
            const Tri& t = tris[size_t(order[size_t(i)])];
            n.box.Set(t.a, true), n.box.Set(t.b, true), n.box.Set(t.c, true);
        }
        const int at = int(nodes.size());
        nodes.push_back(n);
        if (count <= 8) return at;
        const ON_3dVector d = n.box.Diagonal();
        const int axis = d.x > d.y ? (d.x > d.z ? 0 : 2) : (d.y > d.z ? 1 : 2);
        const int half = count / 2;
        std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count,
                         [&](int p, int q) { return mid(tris[size_t(p)])[axis] < mid(tris[size_t(q)])[axis]; });
        const int l = build(first, half), r = build(first + half, count - half);
        nodes[size_t(at)].left = l, nodes[size_t(at)].right = r;
        return at;
    }
    static bool hitsBox(const ON_BoundingBox& b, const ON_3dPoint& o, const ON_3dVector& d, double far)
    {
        double t0 = 0, t1 = far;
        for (int i = 0; i < 3; ++i) {
            if (std::abs(d[i]) < 1e-300) {
                if (o[i] < b.m_min[i] - 1e-9 || o[i] > b.m_max[i] + 1e-9) return false;
                continue;
            }
            double ta = (b.m_min[i] - o[i]) / d[i], tb = (b.m_max[i] - o[i]) / d[i];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta - 1e-9), t1 = std::min(t1, tb + 1e-9);
            if (t0 > t1) return false;
        }
        return true;
    }
    double cast(const ON_3dPoint& o, const ON_3dVector& d) const
    {
        double best = std::numeric_limits<double>::infinity();
        if (nodes.empty()) return best;
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const Node& n = nodes[size_t(stack.back())];
            stack.pop_back();
            if (!hitsBox(n.box, o, d, best)) continue;
            if (n.left >= 0) {
                stack.push_back(n.left), stack.push_back(n.right);
                continue;
            }
            for (int i = n.first; i < n.first + n.count; ++i) {
                const Tri& t = tris[size_t(order[size_t(i)])];
                const ON_3dVector e1 = t.b - t.a, e2 = t.c - t.a, h = ON_CrossProduct(d, e2);
                const double det = e1 * h;
                if (std::abs(det) < 1e-14 * e1.Length() * e2.Length()) continue;
                const double f = 1 / det;
                const ON_3dVector s = o - t.a;
                const double u = f * (s * h);
                if (u < -1e-9 || u > 1 + 1e-9) continue;
                const ON_3dVector q = ON_CrossProduct(s, e1);
                const double v = f * (d * q);
                if (v < -1e-9 || u + v > 1 + 1e-9) continue;
                const double dist = f * (e2 * q);
                if (dist > 0 && dist < best) best = dist;
            }
        }
        return best;
    }
};

// The rectangle with corners a, b in the plane: its lower-left corner and size along the plane's x and y.
void rectIn(const ON_Plane& plane, const ON_3dPoint& a, const ON_3dPoint& b, ON_3dPoint& corner, double& w, double& h)
{
    double ax, ay, bx, by;
    plane.ClosestPointTo(a, &ax, &ay);
    plane.ClosestPointTo(b, &bx, &by);
    corner = plane.PointAt(std::min(ax, bx), std::min(ay, by));
    w = std::abs(bx - ax), h = std::abs(by - ay);
}

int degreeFor(int points) { return std::clamp(points - 1, 1, 3); }

}  // namespace

DrapeResult drapeSurface(const std::vector<std::shared_ptr<const DisplayMesh>>& meshes, const ON_Plane& plane,
                         const ON_3dPoint& a, const ON_3dPoint& b, const DrapeView& view, double spacing)
{
    DrapeResult r;
    ON_3dPoint corner;
    double w = 0, h = 0;
    rectIn(plane, a, b, corner, w, h);
    if (w <= 1e-9 || h <= 1e-9) {
        r.why = "The rectangle has no area.";
        return r;
    }
    if (!(spacing > 0)) spacing = std::max(w, h) / 50;
    r.columns = std::clamp(int(std::ceil(w / spacing - 1e-9)) + 1, 4, 400);
    r.rows = std::clamp(int(std::ceil(h / spacing - 1e-9)) + 1, 4, 400);
    std::vector<RayTree::Tri> tris;
    ON_BoundingBox scene;
    for (const auto& m : meshes) {
        if (!m) continue;
        for (const auto& f : m->faces) {
            const ON_3dPoint &p0 = m->vertices[size_t(f[0])], &p1 = m->vertices[size_t(f[1])], &p2 = m->vertices[size_t(f[2])],
                             &p3 = m->vertices[size_t(f[3])];
            tris.push_back({p0, p1, p2});
            if (f[2] != f[3]) tris.push_back({p0, p2, p3});
            scene.Set(p0, true), scene.Set(p1, true), scene.Set(p2, true), scene.Set(p3, true);
        }
    }
    const RayTree tree(std::move(tris));
    ON_3dVector forward = view.forward;
    if (!forward.Unitize()) forward = -plane.zaxis;
    scene.Set(corner, true), scene.Set(plane.PointAt(w, h) + (corner - plane.origin) * 0, true);
    const double far = scene.IsValid() ? scene.Diagonal().Length() + corner.DistanceTo(scene.Center()) + w + h + 1 : 1e6;
    std::vector<std::vector<ON_3dPoint>> cv{size_t(r.columns), std::vector<ON_3dPoint>(size_t(r.rows))};
    double px, py;
    plane.ClosestPointTo(corner, &px, &py);
    for (int i = 0; i < r.columns; ++i)
        for (int j = 0; j < r.rows; ++j) {
            const ON_3dPoint p = plane.PointAt(px + w * i / (r.columns - 1), py + h * j / (r.rows - 1));
            ON_3dPoint o;
            ON_3dVector d;
            if (view.perspective) {
                o = view.eye, d = p - view.eye;
                if (!d.Unitize()) d = forward;
            } else {
                d = forward, o = p - far * forward;
            }
            const double t = tree.cast(o, d);
            if (std::isfinite(t)) {
                cv[size_t(i)][size_t(j)] = o + t * d;
                ++r.hits;
            } else {
                cv[size_t(i)][size_t(j)] = p;
            }
        }
    const int du = degreeFor(r.columns), dv = degreeFor(r.rows);
    auto srf = makeSurface(du, dv, clampedUniform(du, r.columns, 0, w), clampedUniform(dv, r.rows, 0, h), cv);
    if (!srf) {
        r.why = "The surface could not be made.";
        return r;
    }
    r.brep = std::make_unique<ON_Brep>();
    {
        ON_Surface* raw = srf.release();
        r.brep->Create(raw);
    }
    return r;
}

// --- Heightfield -----------------------------------------------------------------------------------------------------

HeightfieldResult heightfield(const GrayImage& img, const ON_Plane& plane, const ON_3dPoint& a, const ON_3dPoint& b,
                              int columns, int rows, double height, bool mesh)
{
    HeightfieldResult r;
    if (img.width <= 0 || img.height <= 0) {
        r.why = "The picture has no pixels.";
        return r;
    }
    ON_3dPoint corner;
    double w = 0, h = 0;
    rectIn(plane, a, b, corner, w, h);
    if (w <= 1e-9 || h <= 1e-9) {
        r.why = "The rectangle has no area.";
        return r;
    }
    columns = std::clamp(columns, 2, 1000), rows = std::clamp(rows, 2, 1000);
    double px, py;
    plane.ClosestPointTo(corner, &px, &py);
    auto point = [&](int i, int j) {
        const double u = double(i) / (columns - 1), v = double(j) / (rows - 1);
        return plane.PointAt(px + w * u, py + h * v, img.sample(u, v) * height);
    };
    if (mesh) {
        auto m = std::make_unique<ON_Mesh>((columns - 1) * (rows - 1), columns * rows, false, false);
        for (int j = 0; j < rows; ++j)
            for (int i = 0; i < columns; ++i) m->SetVertex(j * columns + i, point(i, j));
        int f = 0;
        for (int j = 0; j + 1 < rows; ++j)
            for (int i = 0; i + 1 < columns; ++i)
                m->SetQuad(f++, j * columns + i, j * columns + i + 1, (j + 1) * columns + i + 1, (j + 1) * columns + i);
        m->ComputeVertexNormals();
        m->Compact();
        r.mesh = std::move(m);
        return r;
    }
    std::vector<std::vector<ON_3dPoint>> cv{size_t(columns), std::vector<ON_3dPoint>(size_t(rows))};
    for (int i = 0; i < columns; ++i)
        for (int j = 0; j < rows; ++j) cv[size_t(i)][size_t(j)] = point(i, j);
    const int du = degreeFor(columns), dv = degreeFor(rows);
    auto srf = makeSurface(du, dv, clampedUniform(du, columns, 0, w), clampedUniform(dv, rows, 0, h), cv);
    if (!srf) {
        r.why = "The surface could not be made.";
        return r;
    }
    r.brep = std::make_unique<ON_Brep>();
    {
        ON_Surface* raw = srf.release();
        r.brep->Create(raw);
    }
    return r;
}

// --- TweenSurfaces ---------------------------------------------------------------------------------------------------

namespace {

// The surface as NURBS with its domain 0..1 each way.
bool normalized(const ON_Surface& s, ON_NurbsSurface& n)
{
    if (!s.GetNurbForm(n)) return false;
    n.SetDomain(0, 0, 1);
    n.SetDomain(1, 0, 1);
    return true;
}

// Makes a and b alike in direction dir: the same degree, and each one's knots inserted into the other.
bool matchDirection(ON_NurbsSurface& a, ON_NurbsSurface& b, int dir)
{
    const int order = std::max(a.Order(dir), b.Order(dir));
    if (a.Order(dir) < order && !a.IncreaseDegree(dir, order - 1)) return false;
    if (b.Order(dir) < order && !b.IncreaseDegree(dir, order - 1)) return false;
    auto knots = [dir](const ON_NurbsSurface& s) {
        std::vector<std::pair<double, int>> k;  // interior knots with multiplicity
        const int deg = s.Degree(dir), count = s.KnotCount(dir);
        for (int i = deg; i < count - deg;) {
            const double t = s.Knot(dir, i);
            int m = s.KnotMultiplicity(dir, i);
            k.emplace_back(t, m);
            i += m;
        }
        return k;
    };
    for (int pass = 0; pass < 2; ++pass) {
        ON_NurbsSurface& to = pass == 0 ? a : b;
        const ON_NurbsSurface& from = pass == 0 ? b : a;
        for (const auto& [t, m] : knots(from)) {
            int have = 0;
            for (const auto& [u, mu] : knots(to))
                if (std::abs(u - t) < 1e-10) have = mu;
            if (m > have && !to.InsertKnot(dir, t, m)) return false;
        }
    }
    return a.CVCount(dir) == b.CVCount(dir);
}

}  // namespace

TweenSurfacesResult tweenSurfaces(const ON_Surface& sa, const ON_Surface& sb, int count, TweenSrfMatch match, int samples)
{
    TweenSurfacesResult r;
    count = std::clamp(count, 1, 1000);
    ON_NurbsSurface a, b;
    if (!normalized(sa, a) || !normalized(sb, b)) {
        r.why = "The surfaces could not be read.";
        return r;
    }
    if (match == TweenSrfMatch::SamplePoints) {
        samples = std::clamp(samples, 2, 200);
        for (int k = 1; k <= count; ++k) {
            const double f = double(k) / (count + 1);
            std::vector<std::vector<ON_3dPoint>> grid{size_t(samples), std::vector<ON_3dPoint>(size_t(samples))};
            for (int j = 0; j < samples; ++j)
                for (int i = 0; i < samples; ++i) {
                    const double u = double(i) / (samples - 1), v = double(j) / (samples - 1);
                    grid[size_t(j)][size_t(i)] = a.PointAt(u, v) * (1 - f) + b.PointAt(u, v) * f;
                }
            auto s = interpolateGrid(grid, 3, 3);
            if (!s) {
                r.surfaces.clear();
                r.why = "The sampled points could not make a surface.";
                return r;
            }
            r.surfaces.push_back(std::move(s));
        }
        return r;
    }
    if (match == TweenSrfMatch::Refit) {
        if (!matchDirection(a, b, 0) || !matchDirection(a, b, 1)) {
            r.why = "The surfaces could not be made alike.";
            return r;
        }
    }
    if (a.Order(0) != b.Order(0) || a.Order(1) != b.Order(1) || a.CVCount(0) != b.CVCount(0) || a.CVCount(1) != b.CVCount(1)) {
        r.why = "The surfaces are built differently (other degrees or point counts): use Matching=Refit or SamplePoints.";
        return r;
    }
    for (int dir = 0; dir < 2; ++dir)
        for (int i = 0; i < a.KnotCount(dir); ++i)
            if (std::abs(a.Knot(dir, i) - b.Knot(dir, i)) > 1e-9) {
                r.why = "The surfaces' knots differ: use Matching=Refit or SamplePoints.";
                return r;
            }
    const bool rational = a.IsRational() || b.IsRational();
    if (rational) a.MakeRational(), b.MakeRational();
    for (int k = 1; k <= count; ++k) {
        const double f = double(k) / (count + 1);
        auto s = std::make_unique<ON_NurbsSurface>(a);
        for (int i = 0; i < a.CVCount(0); ++i)
            for (int j = 0; j < a.CVCount(1); ++j) {
                ON_4dPoint p, q;
                a.GetCV(i, j, p);
                b.GetCV(i, j, q);
                s->SetCV(i, j, ON_4dPoint(p.x * (1 - f) + q.x * f, p.y * (1 - f) + q.y * f, p.z * (1 - f) + q.z * f,
                                          p.w * (1 - f) + q.w * f));
            }
        r.surfaces.push_back(std::move(s));
    }
    return r;
}

// --- SrfPtGrid -------------------------------------------------------------------------------------------------------

std::unique_ptr<ON_NurbsSurface> surfaceFromGrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool through, int degree)
{
    const size_t rows = grid.size(), cols = rows ? grid[0].size() : 0;
    if (rows < 2 || cols < 2) return nullptr;
    for (const auto& row : grid)
        if (row.size() != cols) return nullptr;
    if (through) return interpolateGrid(grid, degree, degree);
    const int du = std::clamp(degree, 1, int(cols) - 1), dv = std::clamp(degree, 1, int(rows) - 1);
    std::vector<std::vector<ON_3dPoint>> cv(cols, std::vector<ON_3dPoint>(rows));
    for (size_t r = 0; r < rows; ++r)
        for (size_t c = 0; c < cols; ++c) cv[c][r] = grid[r][c];
    return makeSurface(du, dv, clampedUniform(du, int(cols), 0, 1), clampedUniform(dv, int(rows), 0, 1), cv);
}

std::unique_ptr<ON_NurbsSurface> surfaceThroughGrid(const std::vector<std::vector<ON_3dPoint>>& grid, bool closedU, bool closedV,
                                                    std::vector<double>* us, std::vector<double>* vs)
{
    const size_t nr = grid.size(), nc = nr ? grid[0].size() : 0;
    if (nr < 2 || nc < 2) return nullptr;
    for (const auto& row : grid)
        if (row.size() != nc) return nullptr;
    // Columns (rows) carried on round the seam on each side; the end conditions' effect dies away by about a quarter a
    // span, so eight spans leave nothing of it at the seam.
    const size_t wu = closedU && nc >= 5 ? std::min<size_t>(8, nc - 2) : 0;
    const size_t wv = closedV && nr >= 5 ? std::min<size_t>(8, nr - 2) : 0;
    const auto wrapped = [](long i, size_t n, bool closed) {
        if (!closed) return size_t(i);
        const long period = long(n) - 1;
        long m = i % period;
        if (m < 0) m += period;
        return size_t(m);
    };
    const size_t R = nr + 2 * wv, C = nc + 2 * wu;
    std::vector<std::vector<ON_3dPoint>> ext(R, std::vector<ON_3dPoint>(C));
    for (size_t r = 0; r < R; ++r)
        for (size_t c = 0; c < C; ++c)
            ext[r][c] = grid[wrapped(long(r) - long(wv), nr, wv > 0)][wrapped(long(c) - long(wu), nc, wu > 0)];
    const int du = std::clamp(3, 1, int(C) - 1), dv = std::clamp(3, 1, int(R) - 1);
    const auto tu = averagedChords(ext);
    std::vector<std::vector<ON_3dPoint>> cols(C, std::vector<ON_3dPoint>(R));
    for (size_t r = 0; r < R; ++r)
        for (size_t c = 0; c < C; ++c) cols[c][r] = ext[r][c];
    const auto tv = averagedChords(cols);
    if (tu.empty() || tv.empty()) return nullptr;
    const auto ku = averagedKnots(tu, du), kv = averagedKnots(tv, dv);
    auto rows = ext;
    if (!interpolateRows(rows, tu, ku, du)) return nullptr;
    std::vector<std::vector<ON_3dPoint>> across(C, std::vector<ON_3dPoint>(R));
    for (size_t r = 0; r < R; ++r)
        for (size_t c = 0; c < C; ++c) across[c][r] = rows[r][c];
    if (!interpolateRows(across, tv, kv, dv)) return nullptr;
    auto s = makeSurface(du, dv, ku, kv, across);
    if (!s) return nullptr;
    if (wu && !s->Trim(0, ON_Interval(tu[wu], tu[wu + nc - 1]))) return nullptr;
    if (wv && !s->Trim(1, ON_Interval(tv[wv], tv[wv + nr - 1]))) return nullptr;
    // The seam's two sides are the same points but for rounding: made the same numbers, so the surface is closed.
    if (wu)
        for (int j = 0; j < s->CVCount(1); ++j) {
            ON_3dPoint q;
            s->GetCV(0, j, q);
            s->SetCV(s->CVCount(0) - 1, j, q);
        }
    if (wv)
        for (int i = 0; i < s->CVCount(0); ++i) {
            ON_3dPoint q;
            s->GetCV(i, 0, q);
            s->SetCV(i, s->CVCount(1) - 1, q);
        }
    if (us) us->assign(tu.begin() + long(wu), tu.begin() + long(wu + nc));
    if (vs) vs->assign(tv.begin() + long(wv), tv.begin() + long(wv + nr));
    return s->IsValid() ? std::move(s) : nullptr;
}

// --- DevLoft ---------------------------------------------------------------------------------------------------------

namespace {

// How far the ruling A(s)-B(t) is from developable: the triple product of the two tangents and the ruling, unitless.
double twist(const ON_Curve& A, const ON_Curve& B, double s, double t)
{
    ON_3dPoint pa, pb;
    ON_3dVector da, db;
    A.Ev1Der(s, pa, da);
    B.Ev1Der(t, pb, db);
    const ON_3dVector rr = pb - pa;
    const double scale = da.Length() * db.Length() * rr.Length();
    if (scale <= 1e-300) return 0;
    return ON_TripleProduct(da, db, rr) / scale;
}

// The angle (degrees) between the surface's normals at the two ends of a ruling.
double turnAlong(const ON_Curve& A, const ON_Curve& B, double s, double t)
{
    const ON_3dPoint pa = A.PointAt(s), pb = B.PointAt(t);
    ON_3dVector na = ON_CrossProduct(A.TangentAt(s), pb - pa), nb = ON_CrossProduct(B.TangentAt(t), pb - pa);
    if (!na.Unitize() || !nb.Unitize()) return 0;
    return std::acos(std::clamp(std::abs(na * nb), 0.0, 1.0)) * 180 / ON_PI;
}

}  // namespace

DevLoftResult developableLoft(const ON_Curve& a, const ON_Curve& bIn, double tol)
{
    DevLoftResult r;
    if (a.IsClosed() != bIn.IsClosed()) {
        r.why = "Pick two open curves or two closed ones.";
        return r;
    }
    const bool closed = a.IsClosed();
    std::unique_ptr<ON_Curve> b(bIn.DuplicateCurve());
    // Run both the same way.
    if (!closed) {
        const double same = a.PointAtStart().DistanceTo(b->PointAtStart()) + a.PointAtEnd().DistanceTo(b->PointAtEnd());
        const double crossed = a.PointAtStart().DistanceTo(b->PointAtEnd()) + a.PointAtEnd().DistanceTo(b->PointAtStart());
        if (crossed < same) b->Reverse();
    } else {
        // Closed: turning the same way round their common middle.
        const ON_3dPoint ca = a.BoundingBox().Center(), cb = b->BoundingBox().Center();
        auto turn = [](const ON_Curve& c, const ON_3dPoint& m) {
            ON_3dVector n = ON_3dVector::ZeroVector;
            const int k = 64;
            ON_3dPoint prev = c.PointAt(c.Domain().ParameterAt(0));
            for (int i = 1; i <= k; ++i) {
                const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(double(i) / k));
                n += ON_CrossProduct(prev - m, p - m);
                prev = p;
            }
            return n;
        };
        if (turn(a, ca) * turn(*b, cb) < 0) b->Reverse();
    }
    const ON_Interval da = a.Domain(), db = b->Domain();
    // A closed curve's parameter goes on round past its end.
    auto onBt = [&](double t) {
        if (!closed) return t;
        double x = std::fmod(t - db.Min(), db.Length());
        if (x < 0) x += db.Length();
        return db.Min() + x;
    };
    auto onB = [&](double t) { return b->PointAt(onBt(t)); };
    auto tw = [&](double s, double t) { return twist(a, *b, s, onBt(t)); };
    const int M = 48;
    std::vector<double> ss, ts;
    // Start: the ends together (open), else the nearest point of b.
    double tPrev = db.Min();
    if (closed) {
        tPrev = closestParameter(*b, a.PointAt(da.Min()));
    }
    const double window = 0.25 * db.Length();
    for (int i = 0; i <= M; ++i) {
        const double s = da.ParameterAt(double(i) / M);
        double guess = i == 0 ? tPrev : ts.back() + (db.Length() / M);
        if (!closed) guess = std::clamp(guess, db.Min(), db.Max());
        if (!closed && i == 0) guess = db.Min();
        if (!closed && i == M) guess = db.Max();
        // Ends of open curves meet ends; elsewhere the nearest t to the guess where the ruling is developable.
        double best = guess;
        const bool endFixed = !closed && (i == 0 || i == M);
        if (!endFixed && std::abs(tw(s, guess)) > 1e-9) {
            const int K = 64;
            double bestErr = std::abs(tw(s, guess)), bestGap = 0;
            double lo = closed ? guess - window : std::max(db.Min(), i ? ts.back() : db.Min());
            double hi = closed ? guess + window : std::min(db.Max(), guess + window);
            if (!closed) lo = std::max(lo, guess - window);
            double tp = lo, fp = tw(s, tp);
            bool found = false;
            for (int k = 1; k <= K; ++k) {
                const double tk = lo + (hi - lo) * k / K, fk = tw(s, tk);
                if (std::abs(fk) < bestErr && !found) bestErr = std::abs(fk), best = tk;
                if ((fp <= 0) != (fk <= 0)) {
                    double x0 = tp, x1 = tk, f0 = fp;
                    for (int it = 0; it < 60; ++it) {
                        const double xm = (x0 + x1) / 2, fm = tw(s, xm);
                        if ((f0 <= 0) == (fm <= 0)) x0 = xm, f0 = fm;
                        else x1 = xm;
                    }
                    const double root = (x0 + x1) / 2, gap = std::abs(root - guess);
                    if (!found || gap < bestGap) best = root, bestGap = gap, found = true;
                }
                tp = tk, fp = fk;
            }
        }
        if (!closed && i > 0) best = std::max(best, ts.back());
        ss.push_back(s);
        ts.push_back(best);
    }
    if (closed) ts.back() = ts.front() + db.Length();  // the last ruling closes the loop on the first
    // Rulings that pile up on one place of b (no developable partner near: the best was the same point again) or come
    // close made the edges fold back on themselves, and drawing such a surface hung DNURBS (the user, 2026-11-16, two
    // skew lines): the partners spread out to at least a fifth of an even step, still in order.
    if (!closed) {
        const double gap = 0.2 * db.Length() / M;
        for (int i = 1; i <= M; ++i) ts[size_t(i)] = std::max(ts[size_t(i)], ts[size_t(i - 1)] + gap);
        const double span = ts.back() - ts.front();
        if (span > 0)
            for (double& t : ts) t = db.Min() + (t - ts.front()) * db.Length() / span;
    }
    std::vector<std::vector<ON_3dPoint>> grid;
    std::vector<double> ku;
    // The surface for these partners: both edges through their points at the same parameters, joined by straight lines.
    auto build = [&](const std::vector<double>& partners) -> std::unique_ptr<ON_NurbsSurface> {
        grid.assign(2, std::vector<ON_3dPoint>(size_t(M + 1)));
        r.deviation = 0;
        for (int i = 0; i <= M; ++i) {
            grid[0][size_t(i)] = a.PointAt(ss[size_t(i)]);
            grid[1][size_t(i)] = onB(partners[size_t(i)]);
            if (closed && i == M) grid[1][size_t(i)] = grid[1][0], grid[0][size_t(i)] = grid[0][0];
            r.deviation = std::max(r.deviation, turnAlong(a, *b, ss[size_t(i)], onBt(partners[size_t(i)])));
        }
        auto tu = averagedChords(grid);
        if (tu.empty()) return nullptr;
        ku = averagedKnots(tu, 3);
        auto rows = grid;
        if (!interpolateRows(rows, tu, ku, 3)) return nullptr;
        std::vector<std::vector<ON_3dPoint>> cv{size_t(M + 1), std::vector<ON_3dPoint>(2)};
        for (int i = 0; i <= M; ++i) cv[size_t(i)][0] = rows[0][size_t(i)], cv[size_t(i)][1] = rows[1][size_t(i)];
        return makeSurface(3, 1, ku, {0, 0, 1, 1}, cv);
    };
    // Whether an edge of it runs back on itself somewhere: how far along its row of points (the polyline through them)
    // each place of the edge lies must never go down.
    auto folds = [&](const ON_NurbsSurface& sf) {
        const ON_Interval U = sf.Domain(0), V = sf.Domain(1);
        for (int row = 0; row < 2; ++row) {
            const auto& pts = grid[size_t(row)];
            std::vector<double> at(pts.size(), 0.0);
            for (size_t i = 1; i < pts.size(); ++i) at[i] = at[i - 1] + pts[i].DistanceTo(pts[i - 1]);
            const double total = at.back();
            if (!(total > 0)) continue;
            double last = -1;
            const int n = 400;
            for (int k = 0; k <= n; ++k) {
                const ON_3dPoint p = sf.PointAt(U.ParameterAt(double(k) / n), row == 0 ? V.Min() : V.Max());
                double best = 1e300, along = 0;
                for (size_t i = 0; i + 1 < pts.size(); ++i) {
                    const ON_Line seg(pts[i], pts[i + 1]);
                    double t = 0;
                    seg.ClosestPointTo(p, &t);
                    t = std::clamp(t, 0.0, 1.0);
                    const double d = seg.PointAt(t).DistanceTo(p);
                    if (d < best) best = d, along = at[i] + t * (at[i + 1] - at[i]);
                }
                if (along < last - 1e-6 * total) return true;
                last = std::max(last, along);
            }
        }
        return false;
    };
    auto srf = build(ts);
    if (srf && !closed && folds(*srf)) {
        // Still folded: partners at even steps along b instead (a plain ruled surface, its turn reported).
        std::vector<double> even(ts.size());
        for (int i = 0; i <= M; ++i) even[size_t(i)] = db.ParameterAt(double(i) / M);
        srf = build(even);
    }
    if (!srf) {
        r.why = grid.empty() ? "The curves are too short." : "The surface could not be made.";
        return r;
    }
    for (int i = 0; i <= M; i += 4) r.rulings.emplace_back(grid[0][size_t(i)], grid[1][size_t(i)]);
    if (r.deviation < 1e-6) r.deviation = 0;
    (void)tol;
    r.brep = std::make_unique<ON_Brep>();
    {
        ON_Surface* raw = srf.release();
        r.brep->Create(raw);
    }
    return r;
}

}  // namespace dn
