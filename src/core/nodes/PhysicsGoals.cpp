// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72D: more goals for the physics solver (PhysicsGoals.h). Our own code: each goal is a small projection; scalar
// constraints are projected along their gradient as in position-based dynamics.
#include "core/nodes/PhysicsGoals.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "core/CurveMath.h"
#include "core/SurfaceTools.h"

namespace dn::nodes::physics {

namespace {

double positive(double d) { return std::isfinite(d) && d > 0 ? d : 0; }

template <class G>
std::shared_ptr<G> make(const char* kind, double strength)
{
    auto g = std::make_shared<G>();
    g->kind = kind;
    g->strength = positive(strength);
    return g;
}

double sizeOf(const ON_3dPoint* p, size_t n)
{
    ON_BoundingBox b;
    for (size_t i = 0; i < n; ++i) b.Set(p[i], i > 0);
    return n ? b.Diagonal().Length() : 0;
}

ON_3dVector turned(const ON_3dVector& v, const ON_3dVector& axis, double angle)
{
    ON_3dVector r = v;
    r.Rotate(angle, axis);
    return r;
}

// The angle between two vectors, 0..π.
double angleBetween(const ON_3dVector& u, const ON_3dVector& v) { return std::atan2(ON_CrossProduct(u, v).Length(), u * v); }

// The circle best through points: its plane (origin at the centre) and radius (Kåsa's least squares in the fitted plane).
bool fitCircle(const ON_3dPoint* p, size_t n, ON_Plane& plane, double& radius)
{
    if (n < 3) return false;
    const ON_Plane pl = fitPlane(p, n);
    double sxx = 0, sxy = 0, syy = 0, sx = 0, sy = 0, sxz = 0, syz = 0, sz = 0;
    std::vector<ON_2dPoint> q(n);
    for (size_t i = 0; i < n; ++i) {
        double u, v;
        pl.ClosestPointTo(p[i], &u, &v);
        q[i] = ON_2dPoint(u, v);
        const double z = u * u + v * v;
        sxx += u * u, sxy += u * v, syy += v * v, sx += u, sy += v, sxz += u * z, syz += v * z, sz += z;
    }
    auto det = [](double a, double b, double c, double d, double e, double f, double g, double h, double i) {
        return a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    };
    const double N = double(n);
    const double d0 = det(sxx, sxy, sx, sxy, syy, sy, sx, sy, N);
    if (std::fabs(d0) < 1e-24) return false;
    const double D = det(-sxz, sxy, sx, -syz, syy, sy, -sz, sy, N) / d0;
    const double E = det(sxx, -sxz, sx, sxy, -syz, sy, sx, -sz, N) / d0;
    const ON_2dPoint c(-D / 2, -E / 2);
    radius = 0;
    for (const ON_2dPoint& x : q) radius += x.DistanceTo(c);
    radius /= N;
    plane = pl;
    plane.SetOrigin(pl.PointAt(c.x, c.y));
    plane.UpdateEquation();
    return std::isfinite(radius);
}

// A mesh's topology helpers: a topology vertex's place, a face's corners as topology vertices, naked vertices.
ON_3dPoint vertexAt(const ON_Mesh& m, int tv) { return m.Vertex(m.Topology().m_topv[tv].m_vi[0]); }

std::vector<int> cornersOf(const ON_Mesh& m, int f)
{
    const ON_MeshTopology& top = m.Topology();
    const ON_MeshFace& face = m.m_F[f];
    std::vector<int> c = {top.m_topv_map[face.vi[0]], top.m_topv_map[face.vi[1]], top.m_topv_map[face.vi[2]]};
    if (face.IsQuad()) c.push_back(top.m_topv_map[face.vi[3]]);
    return c;
}

std::vector<bool> nakedVertices(const ON_Mesh& m)
{
    const ON_MeshTopology& top = m.Topology();
    std::vector<bool> naked(size_t(top.m_topv.Count()), false);
    for (int e = 0; e < top.m_tope.Count(); ++e)
        if (top.m_tope[e].m_topf_count < 2) naked[size_t(top.m_tope[e].m_topvi[0])] = naked[size_t(top.m_tope[e].m_topvi[1])] = true;
    return naked;
}

// The fan round a topology vertex: for each face holding it, the corner before it and the corner after it, chained so
// that each face's "after" is the next face's "before" (in order round the vertex). `closed` when the chain comes round.
struct Fan {
    std::vector<std::array<int, 2>> wedges;  // (before, after) per face, topology vertices
    std::vector<int> faces;
    bool closed = false;
};
std::vector<Fan> fans(const ON_Mesh& m)
{
    const ON_MeshTopology& top = m.Topology();
    std::vector<Fan> out(size_t(top.m_topv.Count()));
    std::vector<std::vector<std::array<int, 3>>> raw(out.size());  // (before, after, face)
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const std::vector<int> c = cornersOf(m, f);
        const int k = int(c.size());
        for (int i = 0; i < k; ++i) raw[size_t(c[size_t(i)])].push_back({c[size_t((i + k - 1) % k)], c[size_t((i + 1) % k)], f});
    }
    for (size_t v = 0; v < out.size(); ++v) {
        auto& r = raw[v];
        if (r.empty()) continue;
        std::vector<bool> used(r.size(), false);
        std::vector<std::array<int, 3>> chain = {r[0]};
        used[0] = true;
        for (size_t step = 1; step < r.size(); ++step) {
            bool found = false;
            for (size_t j = 0; j < r.size() && !found; ++j)
                if (!used[j] && r[j][0] == chain.back()[1]) used[j] = true, chain.push_back(r[j]), found = true;
            if (!found) break;
        }
        Fan& fan = out[v];
        for (const auto& w : chain) fan.wedges.push_back({w[0], w[1]}), fan.faces.push_back(w[2]);
        fan.closed = chain.size() == r.size() && chain.back()[1] == chain.front()[0];
    }
    return out;
}

// Card 77J: written-out gradients.
// The gradient of the angle between u and v with respect to u: -(the part of v across u, made unit) / |u|.
ON_3dVector angleGradU(const ON_3dVector& u, const ON_3dVector& v)
{
    const double lu = u.Length();
    if (lu < 1e-300) return ON_3dVector::ZeroVector;
    const ON_3dVector uh = u / lu;
    ON_3dVector across = v - uh * (v * uh);
    if (!across.Unitize()) return ON_3dVector::ZeroVector;
    return -across / lu;
}
// The gradient of the signed fold (dihedral) of the hinge p0-p1 with tips p2, p3 (Bridson, Marino and Fedkiw 2003,
// "Simulation of clothing with folds and wrinkles": u1..u4 with N1 = (p1 - p0) x (p2 - p0), N2 = (p3 - p0) x (p1 - p0)).
void dihedralGradient(const ON_3dPoint* p, ON_3dVector* g)
{
    for (int i = 0; i < 4; ++i) g[i] = ON_3dVector::ZeroVector;
    const ON_3dVector e = p[1] - p[0];
    const double le = e.Length();
    const ON_3dVector n1 = ON_CrossProduct(p[1] - p[0], p[2] - p[0]), n2 = ON_CrossProduct(p[3] - p[0], p[1] - p[0]);
    const double a1 = n1 * n1, a2 = n2 * n2;
    if (le < 1e-300 || a1 < 1e-300 || a2 < 1e-300) return;
    const ON_3dVector u1 = n1 * (le / a1), u2 = n2 * (le / a2);
    const ON_3dVector eh = e / le;
    g[2] = -u1;
    g[3] = -u2;
    // With this angle's sign (dihedral() above) the tips go along -N; the hinge's ends take the rest, so the four add to 0.
    g[0] = -u1 * (((p[2] - p[1]) * eh) / le) - u2 * (((p[3] - p[1]) * eh) / le);
    g[1] = u1 * (((p[2] - p[0]) * eh) / le) + u2 * (((p[3] - p[0]) * eh) / le);
}

// A goal over a vertex and its fan: point 0 the vertex, wedges as local indices.
class FanGoal : public ConstraintGoal {
public:
    std::vector<std::array<int, 2>> wedges;
    enum class What { AngleSum, Conical } what = What::AngleSum;
    double value(const ON_3dPoint* p) const override
    {
        double s = 0;
        for (size_t i = 0; i < wedges.size(); ++i) {
            const double a = angleBetween(p[wedges[i][0]] - p[0], p[wedges[i][1]] - p[0]);
            s += what == What::Conical && (i % 2) ? -a : a;
        }
        return s;
    }
    void gradient(const ON_3dPoint* p, ON_3dVector* g) const override
    {
        for (size_t i = 0; i < start.size(); ++i) g[i] = ON_3dVector::ZeroVector;
        for (size_t i = 0; i < wedges.size(); ++i) {
            const double sign = what == What::Conical && (i % 2) ? -1.0 : 1.0;
            const ON_3dVector u = p[wedges[i][0]] - p[0], v = p[wedges[i][1]] - p[0];
            const ON_3dVector gu = angleGradU(u, v) * sign, gv = angleGradU(v, u) * sign;
            g[wedges[i][0]] += gu;
            g[wedges[i][1]] += gv;
            g[0] -= gu + gv;
        }
    }
};

std::shared_ptr<FanGoal> fanGoal(const ON_Mesh& m, int v, const Fan& fan, const char* kind, double strength)
{
    auto g = make<FanGoal>(kind, strength);
    std::map<int, int> local = {{v, 0}};
    g->start.push_back(vertexAt(m, v));
    auto loc = [&](int tv) {
        const auto it = local.find(tv);
        if (it != local.end()) return it->second;
        const int i = int(g->start.size());
        local[tv] = i;
        g->start.push_back(vertexAt(m, tv));
        return i;
    };
    for (const auto& w : fan.wedges) g->wedges.push_back({loc(w[0]), loc(w[1])});
    return g;
}

// ---- lengths and angles

class LengthSnapGoal : public Goal {
public:
    std::vector<double> values;
    double nearest(double len) const
    {
        double best = values.front();
        for (double v : values)
            if (std::fabs(v - len) < std::fabs(best - len)) best = v;
        return best;
    }
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        ON_3dVector d = p[1] - p[0];
        const double len = d.Length();
        const double want = nearest(len);
        d = len < 1e-12 ? ON_3dVector::XAxis : d / len;
        m[0] = d * ((len - want) / 2);
        m[1] = -m[0];
        w[0] = w[1] = strength;
    }
    double residual(const ON_3dPoint* p) const override
    {
        const double len = p[0].DistanceTo(p[1]);
        return std::fabs(len - nearest(len));
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override { lines.emplace_back(p[0], p[1]); }
};

class AngleClampGoal : public Goal {
public:
    double lo = 0, hi = ON_PI;
    static double now(const ON_3dPoint* p)
    {
        ON_3dVector da = p[1] - p[0], db = p[3] - p[2];
        if (!da.Unitize() || !db.Unitize()) return 0;
        return std::acos(std::clamp(da * db, -1.0, 1.0));
    }
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        for (int i = 0; i < 4; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        ON_3dVector da = p[1] - p[0], db = p[3] - p[2];
        if (!da.Unitize() || !db.Unitize()) return;
        const double a = std::acos(std::clamp(da * db, -1.0, 1.0));
        const double want = std::clamp(a, lo, hi);
        if (want == a) return;
        ON_3dVector axis = ON_CrossProduct(da, db);
        if (!axis.Unitize()) {
            axis.PerpendicularTo(da);
            if (!axis.Unitize()) return;
        }
        const double turn = (want - a) / 2;
        auto spin = [&](int i, double ang) {
            const ON_3dPoint mid = (p[i] + p[i + 1]) / 2;
            m[i] = mid + turned(p[i] - mid, axis, ang) - p[i];
            m[i + 1] = mid + turned(p[i + 1] - mid, axis, ang) - p[i + 1];
        };
        spin(0, -turn);
        spin(2, turn);
        for (int i = 0; i < 4; ++i) w[i] = strength;
    }
    double residual(const ON_3dPoint* p) const override
    {
        const double a = now(p);
        return a < lo ? lo - a : a > hi ? a - hi : 0;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        lines.emplace_back(p[0], p[1]);
        lines.emplace_back(p[2], p[3]);
    }
};

// Five points a2 a1 j b1 b2: the curvature on each side the same.
class CurvatureMatchGoal : public ConstraintGoal {
public:
    int degree = 0;
    double side(const ON_3dPoint& x, const ON_3dPoint& y, const ON_3dPoint& z, bool atStart) const
    {
        const ON_3dVector e1 = y - x, e2 = z - y;
        if (degree <= 1) {
            // The circle through three points: 2|e1 × e2| / (|e1| |e2| |e1 + e2|).
            const double d = e1.Length() * e2.Length() * (z - x).Length();
            return d > 1e-300 ? 2 * ON_CrossProduct(e1, e2).Length() / d : 0;
        }
        // A degree-d curve's end: (d-1)/d |e1 × e2| / |e|³, e the end leg (e2 at the curve's end, e1 at its start).
        const double e = atStart ? e1.Length() : e2.Length();
        return e > 1e-100 ? (degree - 1.0) / degree * ON_CrossProduct(e1, e2).Length() / (e * e * e) : 0;
    }
    double value(const ON_3dPoint* p) const override { return side(p[0], p[1], p[2], false) - side(p[2], p[3], p[4], true); }
    // Card 77J: the gradient of one side's curvature with respect to its three points x, y, z (added into gx, gy, gz).
    void sideGradient(const ON_3dPoint& x, const ON_3dPoint& y, const ON_3dPoint& z, bool atStart, double sign, ON_3dVector& gx, ON_3dVector& gy,
                      ON_3dVector& gz) const
    {
        const ON_3dVector e1 = y - x, e2 = z - y, e3 = z - x;
        const ON_3dVector c = ON_CrossProduct(e1, e2);
        const double C = c.Length();
        if (C < 1e-300) return;  // straight: the curvature's gradient has no direction here
        const ON_3dVector nh = c / C;
        const ON_3dVector dC1 = ON_CrossProduct(e2, nh), dC2 = ON_CrossProduct(nh, e1);  // d|e1 x e2| / de1, / de2
        ON_3dVector d1, d2, d3(0, 0, 0);  // df / de1, de2, de3
        if (degree <= 1) {
            const double l1 = e1.Length(), l2 = e2.Length(), l3 = e3.Length();
            const double D = l1 * l2 * l3;
            if (D < 1e-300) return;
            const double f = 2 * C / D;
            d1 = dC1 * (2 / D) - e1 * (f / (l1 * l1));
            d2 = dC2 * (2 / D) - e2 * (f / (l2 * l2));
            d3 = -e3 * (f / (l3 * l3));
        } else {
            const ON_3dVector& el = atStart ? e1 : e2;
            const double l = el.Length();
            if (l < 1e-100) return;
            const double k = (degree - 1.0) / degree;
            const double f = k * C / (l * l * l);
            d1 = dC1 * (k / (l * l * l));
            d2 = dC2 * (k / (l * l * l));
            (atStart ? d1 : d2) -= el * (3 * f / (l * l));
        }
        gx += (-d1 - d3) * sign;
        gy += (d1 - d2) * sign;
        gz += (d2 + d3) * sign;
    }
    void gradient(const ON_3dPoint* p, ON_3dVector* g) const override
    {
        for (int i = 0; i < 5; ++i) g[i] = ON_3dVector::ZeroVector;
        sideGradient(p[0], p[1], p[2], false, 1, g[0], g[1], g[2]);
        sideGradient(p[2], p[3], p[4], true, -1, g[2], g[3], g[4]);
    }
};

// ---- shapes of point sets

class AlignGoal : public Goal {
public:
    size_t na = 0;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        const ON_Plane a = fitPlane(p, na), b = fitPlane(p + na, n - na);
        ON_3dVector nb = b.zaxis;
        if (a.zaxis * nb < 0) nb = -nb;
        ON_3dVector normal = a.zaxis + nb;
        if (!normal.Unitize()) normal = a.zaxis;
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint c = i < na ? a.origin : b.origin;
            m[i] = -normal * ((p[i] - c) * normal);
            w[i] = strength;
        }
    }
};

class ConcentricGoal : public Goal {
public:
    std::vector<size_t> ends;  // each set's end in `start`
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        std::vector<ON_Plane> planes(ends.size());
        std::vector<double> radii(ends.size(), 0);
        std::vector<bool> ok(ends.size(), false);
        ON_3dVector centre(0, 0, 0);
        int count = 0;
        for (size_t s = 0, from = 0; s < ends.size(); from = ends[s], ++s) {
            ok[s] = fitCircle(p + from, ends[s] - from, planes[s], radii[s]);
            if (ok[s]) centre += ON_3dVector(planes[s].origin), ++count;
        }
        if (!count) return;
        centre = centre / double(count);
        for (size_t s = 0, from = 0; s < ends.size(); from = ends[s], ++s) {
            if (!ok[s]) continue;
            const ON_3dVector shift = ON_3dPoint(centre) - planes[s].origin;
            for (size_t i = from; i < ends[s]; ++i) {
                double u, v;
                planes[s].ClosestPointTo(p[i], &u, &v);
                ON_2dVector d(u, v);
                if (!d.Unitize()) d = ON_2dVector(1, 0);
                m[i] = planes[s].PointAt(d.x * radii[s], d.y * radii[s]) + shift - p[i];
                w[i] = strength;
            }
        }
    }
};

class RigidGoal : public Goal {
public:
    std::vector<ON_3dVector> rest;  // offsets from the start's centre
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        ON_3dVector c(0, 0, 0);
        for (size_t i = 0; i < n; ++i) c += ON_3dVector(p[i]);
        c = c / double(n);
        // A = Σ (p - c) restᵀ; columns A[k] = Σ (p - c) rest_k.
        ON_3dVector col[3] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
        for (size_t i = 0; i < n; ++i) {
            const ON_3dVector d = ON_3dVector(p[i]) - c;
            col[0] += d * rest[i].x, col[1] += d * rest[i].y, col[2] += d * rest[i].z;
        }
        // The rotation nearest A (Müller et al. 2016): turn q by ω = Σ r_k × a_k / |Σ r_k · a_k| until ω vanishes.
        ON_Quaternion q = ON_Quaternion::Identity;
        for (int it = 0; it < 40; ++it) {
            const ON_3dVector r[3] = {q.Rotate(ON_3dVector::XAxis), q.Rotate(ON_3dVector::YAxis), q.Rotate(ON_3dVector::ZAxis)};
            ON_3dVector omega = ON_CrossProduct(r[0], col[0]) + ON_CrossProduct(r[1], col[1]) + ON_CrossProduct(r[2], col[2]);
            omega = omega / (std::fabs(r[0] * col[0] + r[1] * col[1] + r[2] * col[2]) + 1e-12);
            const double a = omega.Length();
            if (a < 1e-12) break;
            q = ON_Quaternion::Rotation(a, omega / a) * q;
            q.Unitize();
        }
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dPoint(c) + q.Rotate(rest[i]) - p[i], w[i] = strength;
    }
};

// ---- points onto things

class OnSurfaceGoal : public Goal {
public:
    std::shared_ptr<const ON_Surface> surface;
    mutable std::mutex lock;
    mutable double cu = ON_UNSET_VALUE, cv = ON_UNSET_VALUE;  // the last nearest point's (u, v): the next search starts there
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        double u, v;
        {
            std::lock_guard<std::mutex> g(lock);
            u = cu, v = cv;
        }
        double d;
        if (u == ON_UNSET_VALUE) d = dn::nearestOnSurface(*surface, p[0], u, v);
        else d = dn::nearestOnSurfaceNear(*surface, p[0], u, v);
        (void)d;
        {
            std::lock_guard<std::mutex> g(lock);
            cu = u, cv = v;
        }
        m[0] = surface->PointAt(u, v) - p[0];
        w[0] = strength;
    }
};

class SnapGoal : public Goal {
public:
    std::vector<ON_3dPoint> targets;
    double radius = 0;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        double best = ON_DBL_MAX;
        const ON_3dPoint* t = nullptr;
        for (const ON_3dPoint& x : targets)
            if (const double d = x.DistanceTo(p[0]); d < best) best = d, t = &x;
        if (!t || (radius > 0 && best > radius)) {
            m[0] = ON_3dVector::ZeroVector, w[0] = 0;
            return;
        }
        m[0] = *t - p[0], w[0] = strength;
    }
};

// ---- collisions

class CollidePlanarGoal : public Goal {
public:
    double radius = 1;
    ON_Plane plane;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        std::vector<ON_2dPoint> q(n);
        std::vector<ON_2dVector> push(n, ON_2dVector(0, 0));
        std::vector<int> hits(n, 0);
        for (size_t i = 0; i < n; ++i) {
            double u, v;
            plane.ClosestPointTo(p[i], &u, &v);
            q[i] = ON_2dPoint(u, v);
        }
        // Pairs near each other found through a grid of cells two radii across.
        const double reach = 2 * radius, cell = std::max(reach, 1e-9);
        std::map<std::pair<long long, long long>, std::vector<int>> grid;
        for (size_t i = 0; i < n; ++i) grid[{(long long)std::floor(q[i].x / cell), (long long)std::floor(q[i].y / cell)}].push_back(int(i));
        for (size_t i = 0; i < n; ++i) {
            const long long cx = (long long)std::floor(q[i].x / cell), cy = (long long)std::floor(q[i].y / cell);
            for (long long dx = -1; dx <= 1; ++dx)
                for (long long dy = -1; dy <= 1; ++dy) {
                    const auto it = grid.find({cx + dx, cy + dy});
                    if (it == grid.end()) continue;
                    for (int j : it->second) {
                        if (j <= int(i)) continue;
                        ON_2dVector d = q[size_t(j)] - q[i];
                        const double len = d.Length();
                        if (len >= reach) continue;
                        d = len < 1e-12 ? ON_2dVector(1, 0) : d / len;
                        const ON_2dVector s = d * ((reach - len) / 2);
                        push[i] -= s, push[size_t(j)] += s;
                        ++hits[i], ++hits[size_t(j)];
                    }
                }
        }
        for (size_t i = 0; i < n; ++i) {
            const ON_2dVector s = hits[i] ? push[i] / double(hits[i]) : ON_2dVector(0, 0);
            m[i] = plane.PointAt(q[i].x + s.x, q[i].y + s.y) - p[i];
            w[i] = strength;
        }
    }
};

class CollideCurveGoal : public Goal {
public:
    std::shared_ptr<const ON_Curve> curve;
    double radius = 1;
    ON_BoundingBox reach;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i < start.size(); ++i) {
            m[i] = ON_3dVector::ZeroVector, w[i] = 0;
            if (!reach.IsPointIn(p[i])) continue;
            const ON_3dPoint c = curve->PointAt(dn::closestParameter(*curve, p[i]));
            ON_3dVector d = p[i] - c;
            const double len = d.Length();
            if (len >= radius) continue;
            if (len < 1e-12) {
                const ON_3dVector t = curve->TangentAt(dn::closestParameter(*curve, p[i]));
                d.PerpendicularTo(t);
                d.Unitize();
            } else d = d / len;
            m[i] = c + d * radius - p[i];
            w[i] = strength;
        }
    }
    double residual(const ON_3dPoint* p) const override
    {
        double worst = 0;
        for (size_t i = 0; i < start.size(); ++i) {
            const double len = p[i].DistanceTo(curve->PointAt(dn::closestParameter(*curve, p[i])));
            worst = std::max(worst, radius - len);
        }
        return worst;
    }
};

class CollideBodyGoal : public Goal {
public:
    BodyPtr body;
    double margin = 0;
    ON_BoundingBox reach;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i < start.size(); ++i) {
            m[i] = ON_3dVector::ZeroVector, w[i] = 0;
            if (!reach.IsPointIn(p[i])) continue;
            ON_3dPoint c;
            ON_3dVector n;
            const double d = body->distance(p[i], c, n);
            if (d >= margin) continue;
            m[i] = c + n * margin - p[i];
            w[i] = strength;
        }
    }
    double residual(const ON_3dPoint* p) const override
    {
        double worst = 0;
        for (size_t i = 0; i < start.size(); ++i) {
            if (!reach.IsPointIn(p[i])) continue;
            ON_3dPoint c;
            ON_3dVector n;
            worst = std::max(worst, margin - body->distance(p[i], c, n));
        }
        return worst;
    }
};

class SphereBody : public Body {
public:
    ON_3dPoint c;
    double r = 1;
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        normal = p - c;
        const double len = normal.Length();
        normal = len < 1e-12 ? ON_3dVector::ZAxis : normal / len;
        closest = c + normal * r;
        return len - r;
    }
    ON_BoundingBox box() const override { return ON_BoundingBox(c - ON_3dVector(r, r, r), c + ON_3dVector(r, r, r)); }
};

class BoxBody : public Body {
public:
    ON_Plane frame;
    ON_Interval iv[3];
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        const ON_3dVector d = p - frame.origin;
        const double x[3] = {d * frame.xaxis, d * frame.yaxis, d * frame.zaxis};
        const ON_3dVector ax[3] = {frame.xaxis, frame.yaxis, frame.zaxis};
        bool inside = true;
        double c[3];
        for (int k = 0; k < 3; ++k) {
            c[k] = std::clamp(x[k], iv[k].Min(), iv[k].Max());
            if (c[k] != x[k]) inside = false;
        }
        if (!inside) {
            closest = frame.origin + ax[0] * c[0] + ax[1] * c[1] + ax[2] * c[2];
            normal = p - closest;
            const double len = normal.Length();
            normal = normal / len;
            return len;
        }
        // Inside: out through the nearest face.
        int best = 0;
        double bestD = ON_DBL_MAX, sign = 1;
        for (int k = 0; k < 3; ++k) {
            const double lo = x[k] - iv[k].Min(), hi = iv[k].Max() - x[k];
            if (lo < bestD) bestD = lo, best = k, sign = -1;
            if (hi < bestD) bestD = hi, best = k, sign = 1;
        }
        c[best] = sign > 0 ? iv[best].Max() : iv[best].Min();
        closest = frame.origin + ax[0] * c[0] + ax[1] * c[1] + ax[2] * c[2];
        normal = ax[best] * sign;
        return -bestD;
    }
    ON_BoundingBox box() const override
    {
        ON_BoundingBox b;
        for (int i = 0; i < 8; ++i)
            b.Set(frame.origin + frame.xaxis * iv[0][i & 1] + frame.yaxis * iv[1][(i >> 1) & 1] + frame.zaxis * iv[2][(i >> 2) & 1], i > 0);
        return b;
    }
};

class CylinderBody : public Body {
public:
    ON_3dPoint base;
    ON_3dVector axis;  // unit
    double height = 1, r = 1;
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        const ON_3dVector d = p - base;
        const double t = d * axis;
        ON_3dVector radial = d - axis * t;
        const double rr = radial.Length();
        if (rr < 1e-12) radial.PerpendicularTo(axis);
        radial.Unitize();
        const bool in = rr <= r && t >= 0 && t <= height;
        if (!in) {
            const double cr = std::min(rr, r), ct = std::clamp(t, 0.0, height);
            closest = base + axis * ct + radial * cr;
            normal = p - closest;
            const double len = normal.Length();
            normal = normal / len;
            return len;
        }
        const double side = r - rr, bottom = t, top = height - t;
        if (side <= bottom && side <= top) {
            closest = base + axis * t + radial * r, normal = radial;
            return -side;
        }
        if (bottom <= top) {
            closest = base + radial * rr, normal = -axis;
            return -bottom;
        }
        closest = base + axis * height + radial * rr, normal = axis;
        return -top;
    }
    ON_BoundingBox box() const override
    {
        ON_BoundingBox b(base, base + axis * height);
        b.m_min = b.m_min - ON_3dVector(r, r, r), b.m_max = b.m_max + ON_3dVector(r, r, r);
        return b;
    }
};

class MeshBody : public Body {
public:
    std::vector<std::array<ON_3dPoint, 3>> tris;
    ON_BoundingBox bbox;
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        double best = ON_DBL_MAX, winding = 0;
        const std::array<ON_3dPoint, 3>* bestT = nullptr;
        for (const auto& t : tris) {
            const ON_3dPoint c = closestOnTriangle(p, t[0], t[1], t[2]);
            const double d = c.DistanceTo(p);
            if (d < best) best = d, closest = c, bestT = &t;
            // The solid angle of the triangle seen from p (Van Oosterom & Strackee, 1983).
            const ON_3dVector a = t[0] - p, b = t[1] - p, cc = t[2] - p;
            const double la = a.Length(), lb = b.Length(), lc = cc.Length();
            const double num = a * ON_CrossProduct(b, cc);
            const double den = la * lb * lc + (a * b) * lc + (a * cc) * lb + (b * cc) * la;
            winding += 2 * std::atan2(num, den);
        }
        const bool inside = std::fabs(winding) > 2 * ON_PI;
        normal = p - closest;
        const double len = normal.Length();
        if (len > 1e-12) normal = normal / len * (inside ? -1.0 : 1.0);
        else if (bestT) {
            normal = ON_CrossProduct((*bestT)[1] - (*bestT)[0], (*bestT)[2] - (*bestT)[0]);
            normal.Unitize();
            if (winding < 0) normal = -normal;
        }
        return inside ? -best : best;
    }
    ON_BoundingBox box() const override { return bbox; }
};

// The polygon's vector area.
ON_3dVector vectorArea(const ON_3dPoint* p, size_t n)
{
    ON_3dVector a(0, 0, 0);
    for (size_t i = 0; i < n; ++i) a += ON_CrossProduct(ON_3dVector(p[i]), ON_3dVector(p[(i + 1) % n]));
    return a / 2;
}

class AreaGoal : public ConstraintGoal {
public:
    double value(const ON_3dPoint* p) const override { return vectorArea(p, start.size()).Length(); }
    // Card 77J: d|A| / dp_i = (1/2) (p_{i+1} - p_{i-1}) x n, n the unit vector area.
    void gradient(const ON_3dPoint* p, ON_3dVector* g) const override
    {
        const size_t n = start.size();
        ON_3dVector a = vectorArea(p, n);
        const bool flat = !a.Unitize();
        for (size_t i = 0; i < n; ++i)
            g[i] = flat ? ON_3dVector::ZeroVector : ON_CrossProduct(p[(i + 1) % n] - p[(i + n - 1) % n], a) * 0.5;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        for (size_t i = 0; i < start.size(); ++i) lines.emplace_back(p[i], p[(i + 1) % start.size()]);
    }
};

// A hinge's cos(fold): 1 flat, -1 folded right over.
class NoFoldGoal : public ConstraintGoal {
public:
    double value(const ON_3dPoint* p) const override
    {
        const ON_3dVector n1 = ON_CrossProduct(p[1] - p[0], p[2] - p[0]), n2 = ON_CrossProduct(p[3] - p[0], p[1] - p[0]);
        const double l = n1.Length() * n2.Length();
        return l > 1e-300 ? (n1 * n2) / l : 1;
    }
    // Card 77J: d cos(fold) = -sin(fold) d fold.
    void gradient(const ON_3dPoint* p, ON_3dVector* g) const override
    {
        dihedralGradient(p, g);
        const double s = -std::sin(dihedral(p));
        for (int i = 0; i < 4; ++i) g[i] = g[i] * s;
    }
};

// The signed fold of the hinge p0-p1 with tips p2, p3 (radians, 0 flat).
class DihedralGoal : public ConstraintGoal {
public:
    double value(const ON_3dPoint* p) const override { return dihedral(p); }
    void gradient(const ON_3dPoint* p, ON_3dVector* g) const override { dihedralGradient(p, g); }  // card 77J
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        lines.emplace_back(p[0], p[1]);
        lines.emplace_back(p[0], p[2]), lines.emplace_back(p[1], p[2]);
        lines.emplace_back(p[0], p[3]), lines.emplace_back(p[1], p[3]);
    }
};

// Each quad to the square nearest it in its own plane (a similarity fit: z = Σ p conj(q) / Σ |q|², fitted = z q).
class SquareGoal : public Goal {
public:
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const ON_Plane pl = fitPlane(p, 4);
        static const double qx[4] = {-1, 1, 1, -1}, qy[4] = {-1, -1, 1, 1};
        double u[4], v[4], cu = 0, cv = 0;
        for (int i = 0; i < 4; ++i) {
            pl.ClosestPointTo(p[i], &u[i], &v[i]);
            cu += u[i] / 4, cv += v[i] / 4;
        }
        // z = Σ (u + iv)(qx - i qy) / Σ |q|² (= 8).
        double zr = 0, zi = 0;
        for (int i = 0; i < 4; ++i) {
            const double a = u[i] - cu, b = v[i] - cv;
            zr += a * qx[i] + b * qy[i];
            zi += b * qx[i] - a * qy[i];
        }
        zr /= 8, zi /= 8;
        for (int i = 0; i < 4; ++i) {
            const double fu = cu + zr * qx[i] - zi * qy[i], fv = cv + zr * qy[i] + zi * qx[i];
            m[i] = pl.PointAt(fu, fv) - p[i];
            w[i] = strength;
        }
    }
};

}  // namespace

// ---- ConstraintGoal

void ConstraintGoal::gradient(const ON_3dPoint* p, ON_3dVector* g) const { numericGradient(p, g); }

void ConstraintGoal::numericGradient(const ON_3dPoint* p, ON_3dVector* g) const
{
    const size_t n = start.size();
    const double h = 1e-6 * std::max(sizeOf(p, n), 1e-9);
    std::vector<ON_3dPoint> q(p, p + n);
    for (size_t i = 0; i < n; ++i)
        for (int k = 0; k < 3; ++k) {
            const double keep = q[i][k];
            q[i][k] = keep + h;
            const double up = value(q.data());
            q[i][k] = keep - h;
            const double down = value(q.data());
            q[i][k] = keep;
            g[i][k] = (up - down) / (2 * h);
        }
}

void ConstraintGoal::project(const ON_3dPoint* p, ON_3dVector* m, double* w) const
{
    const size_t n = start.size();
    for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = strength;
    const double c = value(p);
    if (!std::isfinite(c)) {
        for (size_t i = 0; i < n; ++i) w[i] = 0;
        return;
    }
    const double target = std::clamp(c, lower, std::max(lower, upper));
    if (target == c) {
        if (lower < upper)  // an inequality that holds does not act
            for (size_t i = 0; i < n; ++i) w[i] = 0;
        return;
    }
    std::vector<ON_3dVector> g(n, ON_3dVector::ZeroVector);
    gradient(p, g.data());
    double gg = 0;
    for (const ON_3dVector& x : g) gg += x * x;
    if (!(gg > 1e-300) || !std::isfinite(gg)) return;
    const double lambda = -(c - target) / gg;
    for (size_t i = 0; i < n; ++i) m[i] = g[i] * lambda;
    // The first-order step overshoots or falls short where the value bends (an angle, a fold's cosine): a few secant
    // steps along the same direction find the scale t that meets the target, so an inequality stops on its bound.
    {
        std::vector<ON_3dPoint> q(n);
        auto at = [&](double t) {
            for (size_t i = 0; i < n; ++i) q[i] = p[i] + m[i] * t;
            return value(q.data()) - target;
        };
        double t0 = 0, f0 = c - target, t1 = 1, f1 = at(1);
        for (int k = 0; k < 6 && std::isfinite(f1) && std::fabs(f1) > 1e-12 * (1 + std::fabs(target)) && f1 != f0; ++k) {
            const double t2 = t1 - f1 * (t1 - t0) / (f1 - f0);
            if (!std::isfinite(t2) || t2 <= 0 || t2 > 4) break;
            t0 = t1, f0 = f1, t1 = t2, f1 = at(t2);
        }
        if (std::isfinite(f1) && std::fabs(f1) < std::fabs(c - target) && t1 > 0 && t1 <= 4)
            for (size_t i = 0; i < n; ++i) m[i] = m[i] * t1;
    }
    double most = 0;
    for (size_t i = 0; i < n; ++i) most = std::max(most, m[i].Length());
    const double cap = maxStep * sizeOf(p, n);
    if (maxStep > 0 && cap > 0 && most > cap)
        for (size_t i = 0; i < n; ++i) m[i] = m[i] * (cap / most);
}

double ConstraintGoal::residual(const ON_3dPoint* p) const
{
    const double c = value(p);
    if (!std::isfinite(c)) return 0;
    return c < lower ? lower - c : c > std::max(lower, upper) ? c - std::max(lower, upper) : 0;
}

// ---- bodies

BodyPtr sphereBody(const ON_3dPoint& centre, double radius)
{
    auto b = std::make_shared<SphereBody>();
    b->c = centre, b->r = std::fabs(radius);
    return b;
}

BodyPtr boxBody(const ON_Plane& frame, const ON_Interval& x, const ON_Interval& y, const ON_Interval& z)
{
    auto b = std::make_shared<BoxBody>();
    b->frame = frame;
    b->iv[0] = x, b->iv[1] = y, b->iv[2] = z;
    for (auto& i : b->iv) i.MakeIncreasing();
    return b;
}

BodyPtr cylinderBody(const ON_3dPoint& base, const ON_3dVector& axis, double radius)
{
    auto b = std::make_shared<CylinderBody>();
    b->base = base, b->axis = axis, b->height = axis.Length(), b->r = std::fabs(radius);
    if (!b->axis.Unitize()) return nullptr;
    return b;
}

BodyPtr meshBody(std::shared_ptr<const ON_Mesh> mesh)
{
    if (!mesh || mesh->m_F.Count() == 0) return nullptr;
    auto b = std::make_shared<MeshBody>();
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const ON_MeshFace& F = mesh->m_F[f];
        b->tris.push_back({mesh->Vertex(F.vi[0]), mesh->Vertex(F.vi[1]), mesh->Vertex(F.vi[2])});
        if (F.IsQuad()) b->tris.push_back({mesh->Vertex(F.vi[0]), mesh->Vertex(F.vi[2]), mesh->Vertex(F.vi[3])});
    }
    for (size_t i = 0; i < b->tris.size(); ++i)
        for (const ON_3dPoint& p : b->tris[i]) b->bbox.Set(p, b->bbox.IsValid());
    return b;
}

// ---- lengths and angles

GoalPtr lengthSnap(const ON_Line& line, const std::vector<double>& values, double strength)
{
    std::vector<double> v;
    for (double x : values)
        if (std::isfinite(x) && x >= 0) v.push_back(x);
    if (v.empty()) return nullptr;
    auto g = make<LengthSnapGoal>("Length Snap", strength);
    g->start = {line.from, line.to};
    g->values = v;
    return g;
}

GoalPtr angleClamp(const ON_Line& a, const ON_Line& b, double lo, double hi, double strength)
{
    auto g = make<AngleClampGoal>("Angle Clamp", strength);
    g->start = {a.from, a.to, b.from, b.to};
    g->lo = std::clamp(std::min(lo, hi), 0.0, ON_PI), g->hi = std::clamp(std::max(lo, hi), 0.0, ON_PI);
    return g;
}

std::vector<GoalPtr> g2(const std::vector<ON_3dPoint>& five, int degree, double strength)
{
    if (five.size() != 5) return {};
    std::vector<GoalPtr> out;
    out.push_back(colinear({five[1], five[2], five[3]}, strength));
    out.push_back(coplanar(five, strength));
    auto c = make<CurvatureMatchGoal>("G2", strength);
    c->start = five;
    c->degree = degree;
    out.push_back(c);
    return out;
}

// ---- shapes

GoalPtr alignFaces(const std::vector<ON_3dPoint>& a, const std::vector<ON_3dPoint>& b, double strength)
{
    if (a.size() < 3 || b.size() < 3) return nullptr;
    auto g = make<AlignGoal>("Align Faces", strength);
    g->start = a;
    g->start.insert(g->start.end(), b.begin(), b.end());
    g->na = a.size();
    return g;
}

GoalPtr concentric(const std::vector<std::vector<ON_3dPoint>>& sets, double strength)
{
    auto g = make<ConcentricGoal>("Concentric", strength);
    for (const auto& s : sets) {
        if (s.size() < 3) continue;
        g->start.insert(g->start.end(), s.begin(), s.end());
        g->ends.push_back(g->start.size());
    }
    if (g->ends.size() < 2) return nullptr;
    return g;
}

GoalPtr rigid(const std::vector<ON_3dPoint>& pts, double strength, std::shared_ptr<const ON_Geometry> source)
{
    if (pts.size() < 2) return nullptr;
    auto g = make<RigidGoal>("Rigid Body", strength);
    g->start = pts;
    ON_3dVector c(0, 0, 0);
    for (const ON_3dPoint& p : pts) c += ON_3dVector(p);
    c = c / double(pts.size());
    for (const ON_3dPoint& p : pts) g->rest.push_back(ON_3dVector(p) - c);
    g->source = std::move(source);
    return g;
}

// ---- onto

GoalPtr onSurface(const ON_3dPoint& p, std::shared_ptr<const ON_Surface> surface, double strength, bool hard)
{
    if (!surface) return nullptr;
    auto g = make<OnSurfaceGoal>("On Surface", strength);
    g->start = {p};
    g->surface = std::move(surface);
    g->hard = hard;
    return g;
}

GoalPtr snapToPoints(const ON_3dPoint& p, const std::vector<ON_3dPoint>& targets, double radius, double strength)
{
    if (targets.empty()) return nullptr;
    auto g = make<SnapGoal>("Snap to Points", strength);
    g->start = {p};
    g->targets = targets;
    g->radius = std::max(radius, 0.0);
    return g;
}

// ---- collisions

GoalPtr collidePlanar(const std::vector<ON_3dPoint>& pts, double radius, const ON_Plane& plane, double strength)
{
    if (pts.empty()) return nullptr;
    auto g = make<CollidePlanarGoal>("Planar Collide", strength);
    g->start = pts;
    g->radius = std::max(radius, 0.0);
    g->plane = plane;
    g->plane.UpdateEquation();
    return g;
}

GoalPtr collideCurve(const std::vector<ON_3dPoint>& pts, std::shared_ptr<const ON_Curve> curve, double radius, double strength)
{
    if (pts.empty() || !curve) return nullptr;
    auto g = make<CollideCurveGoal>("Curve Collide", strength);
    g->start = pts;
    g->curve = std::move(curve);
    g->radius = std::max(radius, 0.0);
    g->reach = g->curve->BoundingBox();
    g->reach.m_min = g->reach.m_min - ON_3dVector(g->radius, g->radius, g->radius) * 1.01;
    g->reach.m_max = g->reach.m_max + ON_3dVector(g->radius, g->radius, g->radius) * 1.01;
    return g;
}

GoalPtr collideBody(const std::vector<ON_3dPoint>& pts, BodyPtr body, double margin, double strength, bool hard)
{
    if (pts.empty() || !body) return nullptr;
    auto g = make<CollideBodyGoal>("Solid Collide", strength);
    g->hard = hard;
    g->start = pts;
    g->body = std::move(body);
    g->margin = std::max(margin, 0.0);
    g->reach = g->body->box();
    const double r = g->margin * 1.01 + 1e-9;
    g->reach.m_min = g->reach.m_min - ON_3dVector(r, r, r);
    g->reach.m_max = g->reach.m_max + ON_3dVector(r, r, r);
    return g;
}

// ---- mesh goals

std::vector<GoalPtr> meshDevelopable(std::shared_ptr<const ON_Mesh> mesh, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    const auto naked = nakedVertices(*mesh);
    const auto fs = fans(*mesh);
    for (size_t v = 0; v < fs.size(); ++v) {
        if (naked[v] || !fs[v].closed || fs[v].wedges.size() < 3) continue;
        auto g = fanGoal(*mesh, int(v), fs[v], "Developable", strength);
        g->lower = g->upper = 2 * ON_PI;
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

std::vector<GoalPtr> meshConical(std::shared_ptr<const ON_Mesh> mesh, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    const auto naked = nakedVertices(*mesh);
    const auto fs = fans(*mesh);
    for (size_t v = 0; v < fs.size(); ++v) {
        if (naked[v] || !fs[v].closed || fs[v].wedges.size() != 4) continue;
        bool quads = true;
        for (int f : fs[v].faces) quads = quads && mesh->m_F[f].IsQuad();
        if (!quads) continue;
        auto g = fanGoal(*mesh, int(v), fs[v], "Conical", strength);
        g->what = FanGoal::What::Conical;
        g->lower = g->upper = 0;
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

std::vector<GoalPtr> meshIsothermal(std::shared_ptr<const ON_Mesh> mesh, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const std::vector<int> c = cornersOf(*mesh, f);
        if (c.size() != 4) continue;
        auto g = make<SquareGoal>("Isothermal", strength);
        for (int v : c) g->start.push_back(vertexAt(*mesh, v));
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

namespace {
// Each inner edge as a hinge: a, b in the order the first face runs them, the tips the corners after b in that face
// and after a in the other.
struct EdgeHinge {
    int a, b, c, d, edge;
};
std::vector<EdgeHinge> edgeHinges(const ON_Mesh& m)
{
    std::vector<EdgeHinge> out;
    const ON_MeshTopology& top = m.Topology();
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        if (te.m_topf_count != 2) continue;
        const std::vector<int> f1 = cornersOf(m, te.m_topfi[0]), f2 = cornersOf(m, te.m_topfi[1]);
        auto after = [](const std::vector<int>& f, int x) {
            for (size_t i = 0; i < f.size(); ++i)
                if (f[i] == x) return f[(i + 1) % f.size()];
            return -1;
        };
        const int v0 = te.m_topvi[0], v1 = te.m_topvi[1];
        // In face 1 the edge runs a -> b.
        const int a = after(f1, v0) == v1 ? v0 : v1, b = a == v0 ? v1 : v0;
        const int c = after(f1, b), d = after(f2, a);
        if (c < 0 || d < 0 || c == a || d == b) continue;
        out.push_back({a, b, c, d, e});
    }
    return out;
}
}  // namespace

std::vector<GoalPtr> meshNoFold(std::shared_ptr<const ON_Mesh> mesh, double maxFold, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    const double lo = std::cos(std::clamp(maxFold, 0.0, ON_PI));
    for (const EdgeHinge& h : edgeHinges(*mesh)) {
        auto g = make<NoFoldGoal>("No Fold", strength);
        g->start = {vertexAt(*mesh, h.a), vertexAt(*mesh, h.b), vertexAt(*mesh, h.c), vertexAt(*mesh, h.d)};
        g->lower = lo, g->upper = 2;  // only a fold past maxFold acts
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

std::vector<GoalPtr> meshHinges(std::shared_ptr<const ON_Mesh> mesh, const std::vector<ON_Line>& edges, const std::vector<double>& angles,
                                double strength, double tolerance)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    const double tol = std::max(tolerance, 1e-12);
    for (const EdgeHinge& h : edgeHinges(*mesh)) {
        const ON_3dPoint A = vertexAt(*mesh, h.a), B = vertexAt(*mesh, h.b);
        const ON_3dPoint C = vertexAt(*mesh, h.c), D = vertexAt(*mesh, h.d);
        bool given = false;
        double rest = 0;
        if (!edges.empty()) {
            int found = -1;
            for (size_t k = 0; k < edges.size() && found < 0; ++k) {
                const ON_Line& l = edges[k];
                if ((l.from.DistanceTo(A) <= tol && l.to.DistanceTo(B) <= tol) || (l.from.DistanceTo(B) <= tol && l.to.DistanceTo(A) <= tol)) found = int(k);
            }
            if (found < 0) continue;
            if (angles.size() == edges.size()) rest = angles[size_t(found)], given = true;
            else if (angles.size() == 1) rest = angles[0], given = true;
        } else if (angles.size() == 1) rest = angles[0], given = true;
        // A hinge whose four points all move (the fold as a constraint projected along its gradient, as the bending
        // constraint of position-based dynamics), so a row of creases can fold a whole plate: a hinge that only turns its
        // two tips (phys.hinge) leaves the crease lines to be dragged along by the panels and stalls on a strip of folds.
        auto g = make<DihedralGoal>("Hinge", strength);
        g->start = {A, B, C, D};
        g->lower = g->upper = given ? rest : dihedral(g->start.data());
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

GoalPtr polygonArea(const std::vector<ON_3dPoint>& pts, double area, double strength)
{
    if (pts.size() < 3) return nullptr;
    auto g = make<AreaGoal>("Polygon Area", strength);
    g->start = pts;
    g->lower = g->upper = area >= 0 ? area : vectorArea(pts.data(), pts.size()).Length();
    return g;
}

// ---- measures

double polygonAreaOf(const ON_3dPoint* p, size_t n) { return vectorArea(p, n).Length(); }

std::vector<double> facePlanarity(const ON_Mesh& m)
{
    std::vector<double> out;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const std::vector<int> c = cornersOf(m, f);
        if (c.size() < 4) {
            out.push_back(0);
            continue;
        }
        std::vector<ON_3dPoint> p;
        for (int v : c) p.push_back(vertexAt(m, v));
        const ON_Plane pl = fitPlane(p.data(), p.size());
        double d = 0;
        for (const ON_3dPoint& x : p) d = std::max(d, std::fabs(pl.DistanceTo(x)));
        out.push_back(d);
    }
    return out;
}

std::vector<double> angleDefects(const ON_Mesh& m, std::vector<int>* which)
{
    std::vector<double> out;
    const auto naked = nakedVertices(m);
    const auto fs = fans(m);
    for (size_t v = 0; v < fs.size(); ++v) {
        if (naked[v] || fs[v].wedges.empty()) continue;
        const ON_3dPoint o = vertexAt(m, int(v));
        double s = 0;
        for (const auto& w : fs[v].wedges) s += angleBetween(vertexAt(m, w[0]) - o, vertexAt(m, w[1]) - o);
        out.push_back(2 * ON_PI - s);
        if (which) which->push_back(int(v));
    }
    return out;
}

std::vector<double> conicalDefects(const ON_Mesh& m)
{
    std::vector<double> out;
    const auto naked = nakedVertices(m);
    const auto fs = fans(m);
    for (size_t v = 0; v < fs.size(); ++v) {
        if (naked[v] || !fs[v].closed || fs[v].wedges.size() != 4) continue;
        const ON_3dPoint o = vertexAt(m, int(v));
        double s = 0;
        for (size_t i = 0; i < 4; ++i) {
            const double a = angleBetween(vertexAt(m, fs[v].wedges[i][0]) - o, vertexAt(m, fs[v].wedges[i][1]) - o);
            s += (i % 2) ? -a : a;
        }
        out.push_back(s);
    }
    return out;
}

}  // namespace dn::nodes::physics
