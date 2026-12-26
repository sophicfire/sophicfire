// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Deform.h"
#include "core/SubD.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/ControlPoints.h"
#include "core/CurveMath.h"
#include "core/Cutting.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

const int kMaxPoints = 120;  // per direction: past this, the result is kept as it is (and said)

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

// Moves the control points of a curve (weights stay: the points they weight move).
void moveCurve(ON_NurbsCurve& c, const Morph& m)
{
    for (int i = 0; i < c.CVCount(); ++i) {
        ON_4dPoint h;
        c.GetCV(i, h);
        const double w = c.IsRational() ? h.w : 1.0;
        const ON_3dPoint p = m(ON_3dPoint(h.x / w, h.y / w, h.z / w));
        if (c.IsRational()) c.SetCV(i, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
        else c.SetCV(i, p);
    }
}

void moveSurface(ON_NurbsSurface& s, const Morph& m)
{
    for (int i = 0; i < s.CVCount(0); ++i)
        for (int j = 0; j < s.CVCount(1); ++j) {
            ON_4dPoint h;
            s.GetCV(i, j, h);
            const double w = s.IsRational() ? h.w : 1.0;
            const ON_3dPoint p = m(ON_3dPoint(h.x / w, h.y / w, h.z / w));
            if (s.IsRational()) s.SetCV(i, j, ON_4dPoint(p.x * w, p.y * w, p.z * w, w));
            else s.SetCV(i, j, p);
        }
}


// Dense LU with partial pivoting, factored once and solved for many right-hand sides.
class Solver {
public:
    explicit Solver(std::vector<double> a, int n) : m_a(std::move(a)), m_n(n), m_piv(static_cast<size_t>(n))
    {
        for (int k = 0; k < n; ++k) {
            int best = k;
            for (int r = k + 1; r < n; ++r)
                if (std::abs(at(r, k)) > std::abs(at(best, k))) best = r;
            m_piv[size_t(k)] = best;
            if (std::abs(at(best, k)) < 1e-14) {
                m_ok = false;
                return;
            }
            if (best != k)
                for (int c = 0; c < n; ++c) std::swap(at(k, c), at(best, c));
            for (int r = k + 1; r < n; ++r) {
                const double f = at(r, k) / at(k, k);
                at(r, k) = f;
                if (f != 0)
                    for (int c = k + 1; c < n; ++c) at(r, c) -= f * at(k, c);
            }
        }
    }
    bool ok() const { return m_ok; }
    void solve(std::vector<ON_3dVector>& b) const
    {
        for (int k = 0; k < m_n; ++k)
            if (m_piv[size_t(k)] != k) std::swap(b[size_t(k)], b[size_t(m_piv[size_t(k)])]);
        for (int r = 0; r < m_n; ++r)
            for (int c = 0; c < r; ++c) b[size_t(r)] -= at(r, c) * b[size_t(c)];
        for (int r = m_n - 1; r >= 0; --r) {
            for (int c = r + 1; c < m_n; ++c) b[size_t(r)] -= at(r, c) * b[size_t(c)];
            b[size_t(r)] = b[size_t(r)] / at(r, r);
        }
    }

private:
    double& at(int r, int c) { return m_a[size_t(r * m_n + c)]; }
    double at(int r, int c) const { return m_a[size_t(r * m_n + c)]; }
    std::vector<double> m_a;
    int m_n;
    std::vector<int> m_piv;
    bool m_ok = true;
};

// The parameters where each control point pulls hardest (Greville), and the matrix of the basis functions there.
std::vector<double> greville(int order, int count, const double* knots)
{
    std::vector<double> g(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        double sum = 0;
        for (int j = 0; j < order - 1; ++j) sum += knots[i + j];
        g[size_t(i)] = sum / (order - 1);
    }
    return g;
}

Solver basisAt(int order, int count, const double* knots, const std::vector<double>& ts)
{
    std::vector<double> a(static_cast<size_t>(count * count), 0.0), N(static_cast<size_t>(order * order));
    for (int r = 0; r < count; ++r) {
        // At a repeated knot, take the span the point belongs to from the side of its neighbours.
        const int side = r + 1 < count && ts[size_t(r)] == ts[size_t(r + 1)] ? -1 : 1;
        const int k = ON_NurbsSpanIndex(order, count, knots, ts[size_t(r)], side, 0);
        std::fill(N.begin(), N.end(), 0.0);
        ON_EvaluateNurbsBasis(order, knots + k, ts[size_t(r)], N.data());
        for (int j = 0; j < order; ++j) a[size_t(r * count + k + j)] = N[size_t(j)];
    }
    return Solver(std::move(a), count);
}

// The control points that put the curve exactly on the deformed shape at its Greville parameters: far closer to the
// deformation than moving the control points themselves, so far fewer points are needed.
// `base` gives the knots (no weights), `shape` the points to follow (may have weights: a circle's exact form).
bool interpolateCurve(const ON_NurbsCurve& base, const ON_NurbsCurve& shape, const Morph& m, ON_NurbsCurve& out)
{
    const auto g = greville(base.Order(), base.CVCount(), base.Knot());
    const Solver solver = basisAt(base.Order(), base.CVCount(), base.Knot(), g);
    if (!solver.ok()) return false;
    std::vector<ON_3dVector> b(g.size());
    for (size_t i = 0; i < g.size(); ++i) b[i] = ON_3dVector(m(shape.PointAt(g[i])));
    solver.solve(b);
    out = base;
    for (int i = 0; i < out.CVCount(); ++i) out.SetCV(i, ON_3dPoint(b[size_t(i)]));
    return true;
}

bool interpolateSurface(const ON_NurbsSurface& base, const ON_NurbsSurface& shape, const Morph& m, ON_NurbsSurface& out)
{
    const int nu = base.CVCount(0), nv = base.CVCount(1);
    const auto gu = greville(base.Order(0), nu, base.Knot(0)), gv = greville(base.Order(1), nv, base.Knot(1));
    const Solver su = basisAt(base.Order(0), nu, base.Knot(0), gu), sv = basisAt(base.Order(1), nv, base.Knot(1), gv);
    if (!su.ok() || !sv.ok()) return false;
    std::vector<std::vector<ON_3dVector>> grid(static_cast<size_t>(nu), std::vector<ON_3dVector>(static_cast<size_t>(nv)));
    // Along u for every v, then along v for every u.
    for (int j = 0; j < nv; ++j) {
        std::vector<ON_3dVector> col(static_cast<size_t>(nu));
        for (int i = 0; i < nu; ++i) col[size_t(i)] = ON_3dVector(m(shape.PointAt(gu[size_t(i)], gv[size_t(j)])));
        su.solve(col);
        for (int i = 0; i < nu; ++i) grid[size_t(i)][size_t(j)] = col[size_t(i)];
    }
    out = base;
    for (int i = 0; i < nu; ++i) {
        std::vector<ON_3dVector> row = grid[size_t(i)];
        sv.solve(row);
        for (int j = 0; j < nv; ++j) out.SetCV(i, j, ON_3dPoint(row[size_t(j)]));
    }
    return true;
}

std::vector<double> spansOf(const ON_NurbsCurve& c)
{
    std::vector<double> k(static_cast<size_t>(c.SpanCount() + 1));
    c.GetSpanVector(k.data());
    return k;
}

std::vector<double> spansOf(const ON_NurbsSurface& s, int dir)
{
    std::vector<double> k(static_cast<size_t>(s.SpanCount(dir) + 1));
    s.GetSpanVector(dir, k.data());
    return k;
}

// The parameters to add: the middle of each span marked, then more so that no span is over twice as long as the one next
// to it. The structure lines then thin out gradually from where the deformation bends most, instead of crowding there.
std::vector<double> gradedCuts(const std::vector<double>& spans, const std::vector<char>& marked)
{
    std::vector<double> k;
    for (size_t s = 0; s + 1 < spans.size(); ++s) {
        k.push_back(spans[s]);
        if (marked[s]) k.push_back(0.5 * (spans[s] + spans[s + 1]));
    }
    k.push_back(spans.back());
    for (bool again = true; again;) {
        again = false;
        std::vector<double> next = {k[0]};
        for (size_t s = 0; s + 1 < k.size(); ++s) {
            const double len = k[s + 1] - k[s];
            const double left = s > 0 ? k[s] - k[s - 1] : len, right = s + 2 < k.size() ? k[s + 2] - k[s + 1] : len;
            if (len > 2.0001 * std::min(left, right)) {
                next.push_back(0.5 * (k[s] + k[s + 1]));
                again = true;
            }
            next.push_back(k[s + 1]);
        }
        k = std::move(next);
    }
    std::vector<double> cuts;
    for (double t : k)
        if (!std::binary_search(spans.begin(), spans.end(), t)) cuts.push_back(t);
    return cuts;
}

// Where the curve between `t0` and `t1` crosses a crease plane, found by sampling and halving; not at the ends.
std::vector<double> crossings(const std::function<ON_3dPoint(double)>& at, double t0, double t1, const Creases& creases, int samples)
{
    std::vector<double> out;
    const double eps = 1e-9 * (t1 - t0);
    for (const ON_Plane& pl : creases.planes) {
        const auto side = [&](double t) { return (at(t) - pl.origin) * pl.zaxis; };
        double a = t0, fa = side(a);
        for (int i = 1; i <= samples; ++i) {
            const double b = t0 + (t1 - t0) * i / samples, fb = side(b);
            if ((fa < 0) != (fb < 0) && fa != 0) {
                double lo = a, hi = b, flo = fa;
                for (int k = 0; k < 60; ++k) {
                    const double mid = 0.5 * (lo + hi), fm = side(mid);
                    if ((fm < 0) == (flo < 0)) lo = mid, flo = fm;
                    else hi = mid;
                }
                const double t = 0.5 * (lo + hi);
                if (t > t0 + eps && t < t1 - eps) out.push_back(t);
            }
            a = b, fa = fb;
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end(), [&](double x, double y) { return y - x <= eps; }), out.end());
    return out;
}

ON_NurbsCurve deformCurve(const ON_NurbsCurve& shape, const Morph& m, double tol, int& added, bool& capped, const Creases& creases = {})
{
    const int start = shape.CVCount();
    // The points to place: a non-rational spline at least cubic on the shape's knots, refined where it misses. A
    // circle's weights are not kept: they would only fit the circle, not the bent circle.
    ON_NurbsCurve base(shape);
    if (base.IsRational()) base.MakeNonRational();
    if (base.Degree() < 3) base.IncreaseDegree(3);  // a straight piece has to be able to bend
    ON_NurbsCurve out;
    if (tol <= 0) {  // a quick look: the shape's own points moved
        out = shape;
        moveCurve(out, m);
        return out;
    }
    if (!creases.empty()) {
        const ON_Interval d = shape.Domain();
        for (double t : crossings([&](double u) { return shape.PointAt(u); }, d.Min(), d.Max(), creases, 64 * shape.SpanCount()))
            base.InsertKnot(t, base.Degree());
    }
    for (int round = 0; round < 12; ++round) {
        if (!interpolateCurve(base, shape, m, out)) {
            out = shape;
            moveCurve(out, m);
            break;
        }
        if (base.CVCount() > kMaxPoints) {
            capped = true;
            break;
        }
        const auto k = spansOf(base);
        std::vector<char> marked(k.size() - 1, 0);
        bool any = false;
        for (size_t sp = 0; sp + 1 < k.size(); ++sp)
            for (int i = 1; i <= 6 && !marked[sp]; ++i) {
                const double t = k[sp] + (k[sp + 1] - k[sp]) * i / 7.0;
                if (m(shape.PointAt(t)).DistanceTo(out.PointAt(t)) > 0.5 * tol) marked[sp] = 1, any = true;
            }
        if (!any) break;
        for (double t : gradedCuts(k, marked)) base.InsertKnot(t, 1);
    }
    added += out.CVCount() - start;
    return out;
}

ON_NurbsSurface deformSurface(const ON_NurbsSurface& shape, const Morph& m, double tol, int& added, bool& capped, const Creases& creases = {})
{
    const int start = shape.CVCount(0) * shape.CVCount(1);
    ON_NurbsSurface base(shape);
    if (base.IsRational()) base.MakeNonRational();
    for (int dir = 0; dir < 2; ++dir)
        if (base.Degree(dir) < 3) base.IncreaseDegree(dir, 3);
    ON_NurbsSurface out;
    if (tol <= 0) {
        out = shape;
        moveSurface(out, m);
        return out;
    }
    // A crease crossing the surface along a parameter line (the common case: a face square to the axis's direction):
    // a full knot there. Found on a few lines across; kept only where they all agree.
    for (int dir = 0; dir < 2 && !creases.empty(); ++dir) {
        const ON_Interval d = shape.Domain(dir), o = shape.Domain(1 - dir);
        const double eps = 1e-7 * d.Length();
        std::vector<double> agreed;
        for (int j = 0; j <= 4; ++j) {
            const double w = o.ParameterAt(0.1 + 0.2 * j);
            const auto ts = crossings([&](double t) { return dir == 0 ? shape.PointAt(t, w) : shape.PointAt(w, t); }, d.Min(), d.Max(), creases,
                                      64 * shape.SpanCount(dir));
            if (j == 0) {
                agreed = ts;
                continue;
            }
            std::vector<double> keep;
            for (double t : agreed)
                for (double u : ts)
                    if (std::abs(t - u) <= eps) {
                        keep.push_back(t);
                        break;
                    }
            agreed = std::move(keep);
        }
        for (double t : agreed) base.InsertKnot(dir, t, base.Degree(dir));
    }
    for (int round = 0; round < 12; ++round) {
        if (!interpolateSurface(base, shape, m, out)) {
            out = shape;
            moveSurface(out, m);
            break;
        }
        if (base.CVCount(0) > kMaxPoints || base.CVCount(1) > kMaxPoints) {
            capped = true;
            break;
        }
        const auto ku = spansOf(base, 0), kv = spansOf(base, 1);
        auto off = [&](double u, double v) { return m(shape.PointAt(u, v)).DistanceTo(out.PointAt(u, v)) > 0.5 * tol; };
        // Along the lines through the interpolated points (Greville parameters) the surface is exact in the other
        // direction, so a miss there says which direction needs more points. A cell that misses only in its middle
        // gets more both ways.
        const auto gu = greville(base.Order(0), base.CVCount(0), base.Knot(0)), gv = greville(base.Order(1), base.CVCount(1), base.Knot(1));
        std::vector<char> needU(ku.size() - 1, 0), needV(kv.size() - 1, 0);
        for (size_t a = 0; a + 1 < ku.size(); ++a)
            for (double v : gv)
                for (double g : {0.25, 0.5, 0.75})
                    if (!needU[a] && off(ku[a] + (ku[a + 1] - ku[a]) * g, v)) needU[a] = 1;
        for (size_t b = 0; b + 1 < kv.size(); ++b)
            for (double u : gu)
                for (double g : {0.25, 0.5, 0.75})
                    if (!needV[b] && off(u, kv[b] + (kv[b + 1] - kv[b]) * g)) needV[b] = 1;
        for (size_t a = 0; a + 1 < ku.size(); ++a)
            for (size_t b = 0; b + 1 < kv.size(); ++b)
                if (!needU[a] && !needV[b] && off(0.5 * (ku[a] + ku[a + 1]), 0.5 * (kv[b] + kv[b + 1]))) needU[a] = needV[b] = 1;
        const bool anyU = std::find(needU.begin(), needU.end(), 1) != needU.end(), anyV = std::find(needV.begin(), needV.end(), 1) != needV.end();
        if (!anyU && !anyV) break;
        if (anyU)
            for (double t : gradedCuts(ku, needU)) base.InsertKnot(0, t, 1);
        if (anyV)
            for (double t : gradedCuts(kv, needV)) base.InsertKnot(1, t, 1);
    }
    added += out.CVCount(0) * out.CVCount(1) - start;
    return out;
}

}  // namespace

Morph bendMorph(const ON_3dPoint& start, const ON_3dPoint& end, const ON_3dPoint& through, bool straight, bool symmetric)
{
    const ON_3dVector a = unit(end - start);
    const double length = start.DistanceTo(end);
    const ON_3dVector toP = through - start;
    ON_3dVector n = toP - (toP * a) * a;
    if (!n.Unitize() || length <= 0) return [](const ON_3dPoint& p) { return p; };
    // The arc starts along the spine and bends toward `through`: its centre lies across the spine from the start.
    const double radius = (toP * toP) / (2.0 * (toP * n));
    const ON_3dPoint centre = start + radius * n;
    const ON_3dVector b = ON_CrossProduct(a, n);
    return [=](const ON_3dPoint& x) {
        const ON_3dVector d = x - start;
        const double s = d * a, h = d * n, w = d * b;
        if (s < 0 && !symmetric) return x;
        double bent = s, past = 0;
        if (straight && std::abs(s) > length) {
            bent = s > 0 ? length : -length;
            past = s - bent;
        }
        const double phi = bent / radius;
        const ON_3dVector out = -std::cos(phi) * n + std::sin(phi) * a;  // from the centre to the spine
        const ON_3dVector along = std::cos(phi) * a + std::sin(phi) * n;  // the spine's direction there
        return ON_3dPoint(centre + (radius - h) * out + past * along + w * b);
    };
}

Morph twistMorph(const ON_3dPoint& start, const ON_3dPoint& end, double angle, bool infinite)
{
    const ON_3dVector a = unit(end - start);
    const double length = start.DistanceTo(end);
    return [=](const ON_3dPoint& x) {
        if (length <= 0) return x;
        double t = ((x - start) * a) / length;
        if (!infinite) t = std::clamp(t, 0.0, 1.0);
        ON_Xform r;
        r.Rotation(angle * t, a, start);
        return r * x;
    };
}

Morph taperMorph(const ON_3dPoint& start, const ON_3dPoint& end, double r0, double r1, bool flat, const ON_3dVector& flatDirection,
                 bool infinite)
{
    const ON_3dVector a = unit(end - start);
    const double length = start.DistanceTo(end);
    ON_3dVector f = flatDirection - (flatDirection * a) * a;
    f.Unitize();
    return [=](const ON_3dPoint& x) {
        if (length <= 0 || r0 == 0) return x;
        const ON_3dVector d = x - start;
        const double s = d * a;
        double t = s / length;
        if (!infinite) t = std::clamp(t, 0.0, 1.0);
        const double k = (r0 + (r1 - r0) * t) / r0;
        if (flat) return ON_3dPoint(x + (k - 1) * (d * f) * f);
        const ON_3dVector across = d - s * a;
        return ON_3dPoint(start + s * a + k * across);
    };
}

Morph stretchMorph(const ON_3dPoint& start, const ON_3dPoint& end, double newLength)
{
    const ON_3dVector a = unit(end - start);
    const double length = start.DistanceTo(end);
    return [=](const ON_3dPoint& x) {
        if (!(length > 0) || !(newLength > 0)) return x;
        const double s = (x - start) * a;
        if (s <= 0) return x;
        const double moved = s >= length ? newLength - length : s * (newLength / length - 1);
        return ON_3dPoint(x + moved * a);
    };
}

Creases stretchCreases(const ON_3dPoint& start, const ON_3dPoint& end, double newLength)
{
    const ON_3dVector a = unit(end - start);
    const double length = start.DistanceTo(end);
    Creases c;
    if (!(length > 0) || !(newLength > 0)) return c;
    c.planes = {ON_Plane(start, a), ON_Plane(end, a)};
    c.affineAt = [=](const ON_3dPoint& x) {
        const double s = (x - start) * a;
        ON_Xform xf = ON_Xform::IdentityTransformation;
        if (s <= 0) return xf;
        if (s >= length) return ON_Xform::TranslationTransformation((newLength - length) * a);
        // Scaling along a about the start: x + (k - 1)((x - start)·a) a.
        const double k1 = newLength / length - 1;
        const double av[3] = {a.x, a.y, a.z};
        const double d = ON_3dVector(start) * a;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) xf.m_xform[i][j] += k1 * av[i] * av[j];
            xf.m_xform[i][3] = -k1 * d * av[i];
        }
        return xf;
    };
    return c;
}

// ---- Flow

namespace {

const int kStations = 512;

std::shared_ptr<CurveFlow::Path> makePath(const ON_Curve& c, bool fromEnd, const ON_Plane& cplane)
{
    auto path = std::make_shared<CurveFlow::Path>();
    path->curve.reset(c.DuplicateCurve());
    if (!path->curve) return nullptr;
    if (fromEnd) path->curve->Reverse();
    const ON_Interval d = path->curve->Domain();
    path->length = arcLength(*path->curve, d.Min(), d.Max());
    path->closed = path->curve->IsClosed();
    if (!(path->length > 0)) return nullptr;
    std::vector<double> lengths(static_cast<size_t>(kStations + 1));
    for (int i = 0; i <= kStations; ++i) lengths[size_t(i)] = path->length * i / kStations;
    path->params = parametersAtLengths(*path->curve, lengths);
    // Frames by double reflection: each one turns as little as it can from the one before.
    path->frames.resize(path->params.size());
    for (size_t i = 0; i < path->params.size(); ++i) {
        CurveFlow::Frame& f = path->frames[i];
        f.p = path->curve->PointAt(path->params[i]);
        f.t = path->curve->TangentAt(path->params[i]);
        if (i == 0) {
            ON_3dVector up = cplane.zaxis - (cplane.zaxis * f.t) * f.t;
            if (!up.Unitize()) {
                up = cplane.yaxis - (cplane.yaxis * f.t) * f.t;
                up.Unitize();
            }
            f.b = up;
            f.n = ON_CrossProduct(f.b, f.t);
            continue;
        }
        const CurveFlow::Frame& g = path->frames[i - 1];
        const ON_3dVector v1 = f.p - g.p;
        const double c1 = v1 * v1;
        if (c1 < 1e-24) {
            f.n = g.n;
            f.b = g.b;
            continue;
        }
        const ON_3dVector nL = g.n - (2 / c1) * (v1 * g.n) * v1, tL = g.t - (2 / c1) * (v1 * g.t) * v1;
        const ON_3dVector v2 = f.t - tL;
        const double c2 = v2 * v2;
        f.n = c2 < 1e-24 ? nL : nL - (2 / c2) * (v2 * nL) * v2;
        f.n = f.n - (f.n * f.t) * f.t;
        f.n.Unitize();
        f.b = ON_CrossProduct(f.t, f.n);
    }
    std::vector<double> xs, ys, zs;
    for (const auto& f : path->frames) xs.push_back(f.n.x), ys.push_back(f.n.y), zs.push_back(f.n.z);
    path->paramAt.fit(lengths, path->params);
    path->lengthAt.fit(path->params, lengths);
    path->nx.fit(lengths, xs);
    path->ny.fit(lengths, ys);
    path->nz.fit(lengths, zs);
    return path;
}

}  // namespace

void CurveFlow::Spline::fit(std::vector<double> xs, std::vector<double> ys)
{
    x = std::move(xs);
    y = std::move(ys);
    const size_t n = x.size();
    m.assign(n, 0.0);
    if (n < 3) return;
    // Natural spline: tridiagonal system for the inner second derivatives.
    std::vector<double> c(n, 0.0), d(n, 0.0);
    for (size_t i = 1; i + 1 < n; ++i) {
        const double h0 = x[i] - x[i - 1], h1 = x[i + 1] - x[i];
        const double diag = 2 * (h0 + h1) - h0 * c[i - 1];
        const double rhs = 6 * ((y[i + 1] - y[i]) / h1 - (y[i] - y[i - 1]) / h0) - h0 * d[i - 1];
        c[i] = h1 / diag;
        d[i] = rhs / diag;
    }
    for (size_t i = n - 2; i >= 1; --i) {
        m[i] = d[i] - c[i] * m[i + 1];
        if (i == 1) break;
    }
}

double CurveFlow::Spline::operator()(double at) const
{
    if (x.size() < 2) return y.empty() ? 0 : y[0];
    at = std::clamp(at, x.front(), x.back());
    const size_t i = std::min(x.size() - 2, size_t(std::upper_bound(x.begin(), x.end(), at) - x.begin()) - (at > x.front() ? 1 : 0));
    const double h = x[i + 1] - x[i];
    const double a = (x[i + 1] - at) / h, b = (at - x[i]) / h;
    return a * y[i] + b * y[i + 1] + ((a * a * a - a) * m[i] + (b * b * b - b) * m[i + 1]) * h * h / 6;
}

CurveFlow::Frame CurveFlow::Path::at(double s) const
{
    if (closed) {
        s = std::fmod(s, length);
        if (s < 0) s += length;
    }
    const double clamped = std::clamp(s, 0.0, length);
    Frame f;
    // All smooth in the length: the point and direction from the curve at the spline's parameter, the second axis from
    // its own spline, squared up to the direction.
    const double t = paramAt(clamped);
    f.p = curve->PointAt(t);
    f.t = curve->TangentAt(t);
    f.n = ON_3dVector(nx(clamped), ny(clamped), nz(clamped));
    f.n = f.n - (f.n * f.t) * f.t;
    f.n.Unitize();
    f.b = ON_CrossProduct(f.t, f.n);
    f.p += (s - clamped) * f.t;  // straight on past an end
    return f;
}

CurveFlow::CurveFlow(const ON_Curve& base, bool baseFromEnd, const ON_Curve& target, bool targetFromEnd, bool stretch,
                     const ON_Plane& cplane)
    : m_stretch(stretch)
{
    m_base = makePath(base, baseFromEnd, cplane);
    m_target = makePath(target, targetFromEnd, cplane);
    m_ok = m_base && m_target;
}

void CurveFlow::locate(const ON_3dPoint& x, double& s, double& a, double& b) const
{
    const Path& p = *m_base;
    const double t = closestParameter(*p.curve, x);
    s = p.lengthAt(t);  // smooth in the parameter
    // Past an open curve's ends: on along the end's direction.
    if (!p.closed) {
        const Frame& f0 = p.frames.front();
        const Frame& f1 = p.frames.back();
        if (s <= 1e-9 * p.length && (x - f0.p) * f0.t < 0) s = (x - f0.p) * f0.t;
        else if (s >= p.length * (1 - 1e-9) && (x - f1.p) * f1.t > 0) s = p.length + (x - f1.p) * f1.t;
    }
    const Frame f = p.at(s);
    const ON_3dVector d = x - f.p;
    a = d * f.n;
    b = d * f.b;
}

CurveFlow::Frame CurveFlow::targetFrame(double s) const
{
    return m_target->at(m_stretch ? s * m_target->length / m_base->length : s);
}

Morph CurveFlow::morph() const
{
    const CurveFlow self = *this;  // the paths are shared
    return [self](const ON_3dPoint& x) {
        double s = 0, a = 0, b = 0;
        self.locate(x, s, a, b);
        const Frame f = self.targetFrame(s);
        return ON_3dPoint(f.p + a * f.n + b * f.b);
    };
}

ON_Xform CurveFlow::rigid(const ON_3dPoint& at) const
{
    double s = 0, a = 0, b = 0;
    locate(at, s, a, b);
    const Frame from = m_base->at(s), to = targetFrame(s);
    ON_Xform xf;
    xf.Rotation(ON_Plane(from.p, from.t, from.n), ON_Plane(to.p, to.t, to.n));
    return xf;
}

// ---- ArrayCrv

std::vector<double> arrayStations(double length, bool closed, int count, double distance)
{
    std::vector<double> out;
    if (!(length > 0)) return out;
    if (distance > 0) {
        const double eps = 1e-9 * length;
        for (int i = 0;; ++i) {
            const double s = i * distance;
            if (s > length + eps || (closed && s > length - eps && i > 0)) break;
            out.push_back(std::min(s, length));
        }
    } else if (count >= 2) {
        const int gaps = closed ? count : count - 1;
        for (int i = 0; i < count; ++i) out.push_back(length * i / gaps);
    }
    if (out.size() < 2) out.clear();
    return out;
}

std::vector<ON_Xform> arrayAlongCurve(const ON_Curve& path, bool fromEnd, const std::vector<double>& lengths,
                                      ArrayOrient orient, const ON_Plane& cplane)
{
    std::vector<ON_Xform> out;
    const auto p = makePath(path, fromEnd, cplane);
    if (!p) return out;
    const CurveFlow::Frame f0 = p->at(0);
    // The heading in the construction plane (Roadlike), as an angle about its normal.
    auto heading = [&](const ON_3dVector& t, double fallback) {
        const double x = t * cplane.xaxis, y = t * cplane.yaxis;
        return std::hypot(x, y) < 1e-9 ? fallback : std::atan2(y, x);
    };
    const double h0 = heading(f0.t, 0);
    double last = h0;
    for (double s : lengths) {
        const CurveFlow::Frame f = p->at(s);
        ON_Xform xf;
        if (orient == ArrayOrient::Freeform) {
            xf.Rotation(ON_Plane(f0.p, f0.t, f0.n), ON_Plane(f.p, f.t, f.n));
        } else if (orient == ArrayOrient::Roadlike) {
            last = heading(f.t, last);
            ON_Xform turn;
            turn.Rotation(last - h0, cplane.zaxis, f0.p);
            xf = ON_Xform::TranslationTransformation(f.p - f0.p) * turn;
        } else {
            xf = ON_Xform::TranslationTransformation(f.p - f0.p);
        }
        out.push_back(xf);
    }
    return out;
}

// ---- ArraySrf, ArrayCrvOnSrf

ON_3dVector forwardFor(const ON_3dVector& up, const ON_Plane& cplane)
{
    ON_3dVector u = up;
    u.Unitize();
    for (const ON_3dVector& a : {cplane.xaxis, cplane.yaxis, cplane.zaxis}) {
        ON_3dVector f = a - (a * u) * u;
        if (f.Unitize() && f.Length() > 0.5) return f;
    }
    return cplane.xaxis;
}

ON_Xform standOn(const ON_3dPoint& base, const ON_3dVector& up, const ON_3dVector& forward, const SurfaceSpot& spot)
{
    ON_3dVector z0 = up, x0 = forward;
    z0.Unitize();
    x0 = x0 - (x0 * z0) * z0;
    x0.Unitize();
    ON_3dVector z1 = spot.normal;
    z1.Unitize();
    ON_3dVector x1 = spot.heading - (spot.heading * z1) * z1;
    if (!x1.Unitize()) {  // heading along the normal: any direction across it
        x1 = ON_3dVector(z1.z, z1.x, z1.y) - (ON_3dVector(z1.z, z1.x, z1.y) * z1) * z1;
        x1.Unitize();
    }
    ON_Xform xf;
    xf.Rotation(ON_Plane(base, x0, ON_CrossProduct(z0, x0)), ON_Plane(spot.p, x1, ON_CrossProduct(z1, x1)));
    return xf;
}

namespace {

SurfaceSpot spotAt(const ON_BrepFace& f, double u, double v)
{
    SurfaceSpot s;
    s.u = u;
    s.v = v;
    ON_3dVector du, dv;
    f.SurfaceOf()->Ev1Der(u, v, s.p, du, dv);
    s.normal = f.SurfaceOf()->NormalAt(u, v);
    if (f.m_bRev) s.normal = -s.normal;
    s.normal.Unitize();
    s.heading = du;
    return s;
}

}  // namespace

std::vector<SurfaceSpot> surfaceGrid(const ON_BrepFace& face, int nu, int nv, double tol)
{
    std::vector<SurfaceSpot> out;
    const ON_Surface* s = face.SurfaceOf();
    if (!s || nu < 1 || nv < 1) return out;
    auto spread = [&](int dir, int n) {
        const ON_Interval d = s->Domain(dir);
        std::vector<double> at;
        if (n == 1) return std::vector<double>{d.Mid()};
        const int gaps = s->IsClosed(dir) ? n : n - 1;
        for (int i = 0; i < n; ++i) at.push_back(d.ParameterAt(double(i) / gaps));
        return at;
    };
    const auto us = spread(0, nu), vs = spread(1, nv);
    for (double v : vs)
        for (double u : us) {
            if (!insideTrims(face, u, v)) continue;
            SurfaceSpot sp = spotAt(face, u, v);
            if (!sp.normal.IsValid() || sp.normal.Length() < 0.5) continue;
            bool again = false;
            for (const auto& o : out) again = again || o.p.DistanceTo(sp.p) <= tol;
            if (!again) out.push_back(sp);
        }
    return out;
}

std::vector<SurfaceSpot> spotsAlongCurve(const ON_BrepFace& face, const ON_Curve& curve, bool fromEnd,
                                         const std::vector<double>& lengths, double tol, bool& offFace)
{
    offFace = false;
    std::vector<SurfaceSpot> out;
    std::unique_ptr<ON_Curve> c(curve.DuplicateCurve());
    const ON_Surface* s = face.SurfaceOf();
    if (!c || !s) return out;
    if (fromEnd) c->Reverse();
    const ON_Interval d = c->Domain();
    // On the face throughout?
    for (int i = 0; i <= 32; ++i) {
        double u = 0, v = 0;
        if (nearestOnSurface(*s, c->PointAt(d.ParameterAt(i / 32.0)), u, v) > 10 * tol) {
            offFace = true;
            return out;
        }
    }
    const std::vector<double> ts = parametersAtLengths(*c, lengths);
    for (double t : ts) {
        double u = 0, v = 0;
        nearestOnSurface(*s, c->PointAt(t), u, v);
        SurfaceSpot sp = spotAt(face, u, v);
        sp.heading = c->TangentAt(t);
        out.push_back(sp);
    }
    return out;
}

// ---- FlowAlongSrf

namespace {

// The unit directions along u and v at a corner, pointing into the surface.
void cornerDirections(const ON_Surface& s, int corner, ON_3dVector& du, ON_3dVector& dv)
{
    const double u = (corner & 1) ? s.Domain(0).Max() : s.Domain(0).Min(), v = (corner & 2) ? s.Domain(1).Max() : s.Domain(1).Min();
    ON_3dPoint p;
    static const int quadrant[4] = {1, 2, 4, 3};  // read from inside the surface
    s.Ev1Der(u, v, p, du, dv, quadrant[corner & 3]);
    if (corner & 1) du = -du;
    if (corner & 2) dv = -dv;
    du.Unitize();
    dv.Unitize();
}

}  // namespace

int SurfaceFlow::cornerNear(const ON_Surface& s, const ON_3dPoint& p)
{
    int best = 0;
    double d = 1e300;
    for (int c = 0; c < 4; ++c) {
        const ON_3dPoint q = s.PointAt((c & 1) ? s.Domain(0).Max() : s.Domain(0).Min(), (c & 2) ? s.Domain(1).Max() : s.Domain(1).Min());
        if (q.DistanceTo(p) < d) {
            d = q.DistanceTo(p);
            best = c;
        }
    }
    return best;
}

SurfaceFlow::SurfaceFlow(const ON_Surface& base, int baseCorner, const ON_Surface& target, int targetCorner, bool constrain,
                         bool baseFlipped, bool targetFlipped)
    : m_base(base.DuplicateSurface()), m_target(target.DuplicateSurface()), m_baseCorner(baseCorner), m_targetCorner(targetCorner),
      m_constrain(constrain), m_baseSide(baseFlipped ? -1 : 1), m_targetSide(targetFlipped ? -1 : 1)
{
    // Pair the base's directions from its corner with the target's the way they point most alike.
    ON_3dVector bu, bv, tu, tv;
    cornerDirections(*m_base, baseCorner, bu, bv);
    cornerDirections(*m_target, targetCorner, tu, tv);
    m_swap = bu * tv + bv * tu > bu * tu + bv * tv;
}

ON_3dPoint SurfaceFlow::map(const ON_3dPoint& x) const
{
    const ON_Surface& b = *m_base;
    double u = 0, v = 0;
    nearestOnSurface(b, x, u, v);
    ON_3dPoint p;
    ON_3dVector su, sv;
    b.Ev1Der(u, v, p, su, sv);
    ON_3dVector n = ON_CrossProduct(su, sv);
    n.Unitize();
    const ON_3dVector d = x - p;
    const double h = d * n * m_baseSide;  // above the face's front
    // What is left along the surface (past an edge): as steps in the parameters.
    const ON_3dVector along = d - h * n;
    const double a11 = su * su, a12 = su * sv, a22 = sv * sv, det = a11 * a22 - a12 * a12;
    if (std::abs(det) > 1e-24) {
        const double r1 = along * su, r2 = along * sv;
        u += (a22 * r1 - a12 * r2) / det;
        v += (a11 * r2 - a12 * r1) / det;
    }
    // Shares from the base's corner, then the target's parameters from its corner.
    const ON_Interval bu = b.Domain(0), bv = b.Domain(1);
    double fa = bu.NormalizedParameterAt(u), fb = bv.NormalizedParameterAt(v);
    if (m_baseCorner & 1) fa = 1 - fa;
    if (m_baseCorner & 2) fb = 1 - fb;
    if (m_swap) std::swap(fa, fb);
    if (m_targetCorner & 1) fa = 1 - fa;
    if (m_targetCorner & 2) fb = 1 - fb;
    const ON_Surface& t = *m_target;
    const ON_Interval tu = t.Domain(0), tv = t.Domain(1);
    const double s = tu.ParameterAt(fa), r = tv.ParameterAt(fb);
    const double sc = std::clamp(s, tu.Min(), tu.Max()), rc = std::clamp(r, tv.Min(), tv.Max());
    ON_3dPoint q;
    ON_3dVector ts, tr;
    t.Ev1Der(sc, rc, q, ts, tr);
    ON_3dVector tn = ON_CrossProduct(ts, tr);
    tn.Unitize();
    q += (s - sc) * ts + (r - rc) * tr;  // straight on past an edge
    return m_constrain ? q : ON_3dPoint(q + (h * m_targetSide) * tn);
}

Morph SurfaceFlow::morph() const
{
    const SurfaceFlow self = *this;
    return [self](const ON_3dPoint& x) { return self.map(x); };
}

ON_Xform SurfaceFlow::rigid(const ON_3dPoint& at) const
{
    double u = 0, v = 0;
    nearestOnSurface(*m_base, at, u, v);
    ON_3dPoint p;
    ON_3dVector su, sv;
    m_base->Ev1Der(u, v, p, su, sv);
    su.Unitize();
    sv = sv - (sv * su) * su;
    sv.Unitize();
    const double e = 1e-3 * (1 + m_base->BoundingBox().Diagonal().Length());
    const ON_3dPoint o = map(at), x = map(at + e * su), y = map(at + e * sv);
    ON_3dVector ax = x - o, ay = y - o;
    ax.Unitize();
    ay = ay - (ay * ax) * ax;
    ay.Unitize();
    ON_Xform xf;
    xf.Rotation(ON_Plane(at, su, sv), ON_Plane(o, ax, ay));
    return xf;
}

namespace {

// A polysurface cut along the crease planes, each face moved by the linear transform of the side it is on.
std::unique_ptr<ON_Brep> cutAndTransform(const ON_Brep& src, const Morph& m, const Creases& creases, double tol)
{
    auto b = std::make_unique<ON_Brep>(src);
    if (!bakeToNurbs(*b)) return nullptr;
    // Cut along the planes that pass through it.
    const ON_BoundingBox box = b->BoundingBox();
    const double r = 2 * box.Diagonal().Length() + 1;
    std::vector<std::unique_ptr<ON_Brep>> blades;
    std::vector<const ON_Geometry*> cutters;
    for (const ON_Plane& pl : creases.planes) {
        double lo = 1e300, hi = -1e300;
        ON_3dPoint corners[8];
        box.GetCorners(corners);
        for (const auto& c : corners) {
            const double h = (c - pl.origin) * pl.zaxis;
            lo = std::min(lo, h), hi = std::max(hi, h);
        }
        if (!(lo < -tol && hi > tol)) continue;
        ON_Plane at(pl.origin + ((box.Center() - pl.origin) - ((box.Center() - pl.origin) * pl.zaxis) * pl.zaxis), pl.zaxis);
        auto* ps = new ON_PlaneSurface(at);
        ps->SetExtents(0, ON_Interval(-r, r), true);
        ps->SetExtents(1, ON_Interval(-r, r), true);
        auto blade = std::make_unique<ON_Brep>();
        ON_Surface* s = ps;
        if (!blade->Create(s)) return nullptr;
        cutters.push_back(blade.get());
        blades.push_back(std::move(blade));
    }
    if (!cutters.empty()) {
        BrepPieces p = cutBrep(*b, cutters, creases.planes[0].zaxis, tol);
        if (!p.whole) return nullptr;
        b = std::move(p.whole);
    }
    // Where a piece is: the middle of its edges' extent across the planes (it lies between two of them).
    const ON_3dVector n = creases.planes[0].zaxis;
    auto middleOf = [&](const std::vector<const ON_Curve*>& curves) {
        double lo = 1e300, hi = -1e300;
        ON_3dPoint any = ON_3dPoint::UnsetPoint;
        for (const ON_Curve* c : curves)
            for (int i = 0; i <= 8; ++i) {
                const ON_3dPoint q = c->PointAt(c->Domain().ParameterAt(i / 8.0));
                const double h = ON_3dVector(q) * n;
                if (h < lo) lo = h, any = q;
                hi = std::max(hi, h);
            }
        return any + (0.5 * (lo + hi) - ON_3dVector(any) * n) * n;
    };
    // A point inside a face: a small step in from the middle of its longest outer trim (the face is on its left). Its
    // edges may all lie on one crease plane, so they cannot say which side it is on.
    auto insideOf = [&](const ON_BrepFace& face) {
        const ON_BrepLoop* loop = face.OuterLoop();
        const ON_BrepTrim* best = nullptr;
        double longest = -1;
        for (int t = 0; loop && t < loop->TrimCount(); ++t) {
            const ON_BrepTrim* tr = loop->Trim(t);
            const double len = tr->PointAtStart().DistanceTo(tr->PointAt(tr->Domain().Mid())) + tr->PointAt(tr->Domain().Mid()).DistanceTo(tr->PointAtEnd());
            if (len > longest) longest = len, best = tr;
        }
        const ON_Surface* srf = face.SurfaceOf();
        if (!best) return srf->PointAt(srf->Domain(0).Mid(), srf->Domain(1).Mid());
        const double t = best->Domain().Mid();
        const ON_3dPoint uv = best->PointAt(t);
        ON_3dVector d = best->TangentAt(t);
        const double step = 1e-4 * std::max(srf->Domain(0).Length(), srf->Domain(1).Length());
        const ON_3dPoint in(uv.x - d.y * step, uv.y + d.x * step, 0);  // outer trims run counterclockwise
        return srf->PointAt(in.x, in.y);
    };
    // Every face its own surface first (copied before any is moved), as faces may move differently.
    std::vector<char> used(static_cast<size_t>(b->m_S.Count()), 0);
    for (int f = 0; f < b->m_F.Count(); ++f) {
        ON_BrepFace& face = b->m_F[f];
        if (used[size_t(face.m_si)]) {
            face.m_si = b->AddSurface(b->m_S[face.m_si]->DuplicateSurface());
            face.SetProxySurface(b->m_S[face.m_si]);
            used.push_back(1);
        }
        used[size_t(face.m_si)] = 1;
    }
    for (int f = 0; f < b->m_F.Count(); ++f) {
        ON_BrepFace& face = b->m_F[f];
        const int si = face.m_si;
        if (!ON_NurbsSurface::Cast(b->m_S[si])) {  // a plane's own form cannot take a stretch: its NURBS form can, same parameters
            auto* ns = new ON_NurbsSurface;
            if (!b->m_S[si]->GetNurbForm(*ns)) {
                delete ns;
                return nullptr;
            }
            delete b->m_S[si];
            b->m_S[si] = ns;
            face.SetProxySurface(ns);
        }
        if (!b->m_S[si]->Transform(creases.affineAt(insideOf(face)))) return nullptr;
    }
    for (int e = 0; e < b->m_E.Count(); ++e) {
        ON_Curve* c = b->m_E[e].DuplicateCurve();
        if (!c) return nullptr;
        ON_NurbsCurve* nc = ON_NurbsCurve::Cast(c);
        if (!nc) {
            nc = new ON_NurbsCurve;
            if (!c->GetNurbForm(*nc)) return nullptr;
            delete c;
        }
        nc->Transform(creases.affineAt(middleOf({&b->m_E[e]})));
        b->m_E[e].ChangeEdgeCurve(b->AddEdgeCurve(nc));
    }
    for (int v = 0; v < b->m_V.Count(); ++v) b->m_V[v].point = m(b->m_V[v].point);
    b->Compact();
    b->ClearBoundingBox();
    if (!b->IsValid()) return nullptr;
    return b;
}

}  // namespace

Deformed deform(const ON_Geometry& g, const Morph& m, double tol, const Creases& creases)
{
    Deformed out;
    if (const auto* p = ON_Point::Cast(&g)) {
        out.geometry = std::make_unique<ON_Point>(m(p->point));
        return out;
    }
    if (const auto* mesh = ON_Mesh::Cast(&g)) {
        auto made = std::make_unique<ON_Mesh>(*mesh);
        for (int i = 0; i < made->VertexCount(); ++i) {
            const ON_3dPoint q = m(ON_3dPoint(made->Vertex(i)));
            made->SetVertex(i, q);
        }
        made->InvalidateBoundingBoxes();  // card BASE-A: the copy kept the original's box
        made->m_FN.Destroy();
        made->m_N.Destroy();
        made->ComputeFaceNormals();
        made->ComputeVertexNormals();
        out.geometry = std::move(made);
        return out;
    }
    if (const auto* sd = ON_SubD::Cast(&g)) {
        // A SubD (docs/commands/subd_basics.md): its control net's points move; the smooth surface follows them.
        std::vector<ON_3dPoint> pts = subdControlPoints(*sd);
        for (ON_3dPoint& p : pts) p = m(p);
        out.geometry = subdWithControlPoints(*sd, pts);
        if (!out.geometry) out.why = "This SubD cannot be deformed.";
        return out;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        ON_NurbsCurve n;
        if (!c->GetNurbForm(n)) {
            out.why = "This curve cannot be deformed.";
            return out;
        }
        n.SetDomain(c->Domain().Min(), c->Domain().Max());
        out.geometry = std::make_unique<ON_NurbsCurve>(deformCurve(n, m, tol, out.added, out.capped, creases));
        return out;
    }
    const auto* src = ON_Brep::Cast(&g);
    if (!src) {
        out.why = "This kind of object cannot be deformed.";
        return out;
    }
    if (creases.affineAt && tol > 0)
        if (auto cut = cutAndTransform(*src, m, creases, tol)) {
            out.geometry = std::move(cut);
            return out;
        }
    auto b = std::make_unique<ON_Brep>(*src);
    if (!bakeToNurbs(*b)) {
        out.why = "A trimmed face on a circle-based surface cannot be deformed: Rebuild it first.";
        return out;
    }
    for (int si = 0; si < b->m_S.Count(); ++si) {
        const auto* ns = ON_NurbsSurface::Cast(b->m_S[si]);
        ON_NurbsSurface form;
        if (ns) form = *ns;
        else if (!b->m_S[si] || !b->m_S[si]->GetNurbForm(form)) continue;
        auto* made = new ON_NurbsSurface(deformSurface(form, m, tol, out.added, out.capped, creases));
        made->SetDomain(0, b->m_S[si]->Domain(0).Min(), b->m_S[si]->Domain(0).Max());
        made->SetDomain(1, b->m_S[si]->Domain(1).Min(), b->m_S[si]->Domain(1).Max());
        delete b->m_S[si];
        b->m_S[si] = made;
        for (int f = 0; f < b->m_F.Count(); ++f)
            if (b->m_F[f].m_si == si) b->m_F[f].SetProxySurface(made);
    }
    // Every edge its own curve, running as the edge runs, deformed the same way.
    for (int e = 0; e < b->m_E.Count(); ++e) {
        ON_NurbsCurve n;
        if (!b->m_E[e].GetNurbForm(n)) continue;
        auto* made = new ON_NurbsCurve(deformCurve(n, m, tol, out.added, out.capped, creases));
        b->m_E[e].ChangeEdgeCurve(b->AddEdgeCurve(made));
    }
    for (int v = 0; v < b->m_V.Count(); ++v) b->m_V[v].point = m(b->m_V[v].point);
    b->Compact();
    b->ClearBoundingBox();  // the copy kept the original's
    // And the original's edge tolerances: measured again on the deformed shape. Each face is rebuilt to within the tolerance,
    // or kept as it came out once it has kMaxPoints a direction, and each edge on its own, so an edge can lie a little off
    // its face afterwards (a filleted bar tapered by 1.35: a rim 0.06 to 0.09 off the fillet), and a tolerance of 0.001
    // that said otherwise left the solid one "an edge does not lie on its face" away from valid. An edge farther off than
    // the tolerance asked says so in its own tolerance (check valid then counts it as an edge joined with a gap).
    if (tol > 0) {
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            ON_BrepEdge& edge = b->m_E[ei];
            const ON_Interval ed = edge.Domain();
            double gap = 0;
            for (int k = 0; k < edge.m_ti.Count(); ++k) {
                const ON_BrepTrim& t = b->m_T[edge.m_ti[k]];
                const ON_BrepFace* f = t.Face();
                const ON_Surface* sf = f ? f->SurfaceOf() : nullptr;
                if (!sf) continue;
                const ON_Interval td = t.Domain();
                for (int i = 0; i <= 16; ++i) {
                    const double at = i / 16.0;
                    const ON_3dPoint uv = t.PointAt(td.ParameterAt(at));
                    const ON_3dPoint on = sf->PointAt(uv.x, uv.y);
                    // Where the edge is at the same share of its length is no nearer than its nearest point: within the
                    // tolerance there, the nearest point is not looked for.
                    if (edge.PointAt(ed.ParameterAt(t.m_bRev3d ? 1 - at : at)).DistanceTo(on) <= tol) continue;
                    gap = std::max(gap, edge.PointAt(closestParameter(edge, on)).DistanceTo(on));
                }
            }
            if (gap <= tol || gap <= edge.m_tolerance) continue;
            edge.m_tolerance = gap;
            for (int vi : edge.m_vi)
                if (vi >= 0 && vi < b->m_V.Count() && b->m_V[vi].m_tolerance < gap) b->m_V[vi].m_tolerance = gap;
        }
    }
    // A deformation that mirrors (FlowAlongSrf can, with the corners picked) turns a solid inside out: face it out again.
    if (b->IsSolid()) {
        const ON_BoundingBox box = src->BoundingBox();
        const ON_3dPoint c = box.Center();
        const double e = 1e-4 * (1 + box.Diagonal().Length());
        const ON_3dPoint o = m(c);
        const ON_3dVector dx = m(c + ON_3dVector(e, 0, 0)) - o, dy = m(c + ON_3dVector(0, e, 0)) - o, dz = m(c + ON_3dVector(0, 0, e)) - o;
        if (ON_CrossProduct(dx, dy) * dz < 0) {
            b->Flip();
            b->SetSolidOrientationForExperts(1);
        }
    }
    if (!b->IsValid()) {
        out.why = "The deformed object is not valid.";
        return out;
    }
    out.geometry = std::move(b);
    return out;
}

}  // namespace dn
