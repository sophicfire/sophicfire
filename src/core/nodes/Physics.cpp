// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Goal-based form finding (Physics.h; docs/commands/physics_nodes.md). Our own code: each goal is a small projection
// (where it wants its points), the solver averages them per particle with optional momentum.
#include "core/nodes/Physics.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <unordered_map>

#include "core/CurveMath.h"

namespace dn::nodes::physics {

ON_OBJECT_IMPLEMENT(GoalObject, ON_Geometry, "6d2f9a41-8c3e-4b57-a1d0-2e9c7b5f4a83");

namespace {

double positive(double d) { return std::isfinite(d) && d > 0 ? d : 0; }

// Points near each other found quickly: a grid of cells of `cell` size.
struct PointHash {
    double cell = 1;
    std::unordered_map<long long, std::vector<int>> cells;
    static long long key(long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); }
    std::array<long long, 3> at(const ON_3dPoint& p) const
    {
        return {(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell)};
    }
    void add(const ON_3dPoint& p, int i)
    {
        const auto c = at(p);
        cells[key(c[0], c[1], c[2])].push_back(i);
    }
    template <class F>
    void near(const ON_3dPoint& p, F&& f) const
    {
        const auto c = at(p);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = cells.find(key(c[0] + dx, c[1] + dy, c[2] + dz));
                    if (it == cells.end()) continue;
                    for (int i : it->second) f(i);
                }
    }
};

}  // namespace

// The best plane through points (the centroid and the direction they spread least in). Card 72D: shared (Physics.h).
ON_Plane fitPlane(const ON_3dPoint* p, size_t n)
{
    ON_3dPoint c(0, 0, 0);
    for (size_t i = 0; i < n; ++i) c += p[i];
    c = c / double(std::max<size_t>(n, 1));
    double xx = 0, yy = 0, zz = 0, xy = 0, yz = 0, xz = 0;
    for (size_t i = 0; i < n; ++i) {
        const ON_3dVector d = p[i] - c;
        xx += d.x * d.x, yy += d.y * d.y, zz += d.z * d.z, xy += d.x * d.y, yz += d.y * d.z, xz += d.x * d.z;
    }
    double e[3];
    ON_3dVector v[3];
    ON_Plane pl(c, ON_3dVector::ZAxis);
    if (ON_Sym3x3EigenSolver(xx, yy, zz, xy, yz, xz, &e[0], v[0], &e[1], v[1], &e[2], v[2])) {
        int least = 0, most = 0;
        for (int i = 1; i < 3; ++i) {
            if (e[i] < e[least]) least = i;
            if (e[i] > e[most]) most = i;
        }
        if (v[least].Unitize() && v[most].Unitize()) {
            pl = ON_Plane(c, v[most], ON_CrossProduct(v[least], v[most]));
            if (!pl.IsValid()) pl = ON_Plane(c, v[least]);
        }
    }
    return pl;
}

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    // Ericson's region tests (Real-Time Collision Detection, 5.1.5).
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

double dihedral(const ON_3dPoint* p)
{
    ON_3dVector e = p[1] - p[0];
    if (!e.Unitize()) return 0;
    const ON_3dVector n1 = ON_CrossProduct(p[1] - p[0], p[2] - p[0]);
    const ON_3dVector n2 = ON_CrossProduct(p[3] - p[0], p[1] - p[0]);
    return std::atan2(e * ON_CrossProduct(n1, n2), n1 * n2);
}

ON_Plane dragPlane(const ON_Line& ray, const ON_3dPoint& grabbed)
{
    ON_3dVector dir = ray.Direction();
    if (!dir.Unitize()) dir = ON_3dVector::ZAxis;
    ON_Plane pl(grabbed, dir);
    pl.UpdateEquation();
    return pl;
}

bool dragTarget(const ON_Line& ray, const ON_Plane& plane, ON_3dPoint& target)
{
    double s = 0;
    if (!ON_Intersect(ray, plane, &s)) return false;
    target = ray.PointAt(s);
    return target.IsValid();
}

namespace {

ON_3dVector rotated(const ON_3dVector& v, const ON_3dVector& axis, double angle)
{
    ON_3dVector r = v;
    r.Rotate(angle, axis);
    return r;
}

// ---- the goals

class AnchorGoal : public Goal {
public:
    ON_3dPoint target;
    bool lock[3] = {true, true, true};
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        m[0] = ON_3dVector(lock[0] ? target.x - p[0].x : 0, lock[1] ? target.y - p[0].y : 0, lock[2] ? target.z - p[0].z : 0);
        w[0] = strength;
    }
    void show(const ON_3dPoint*, std::vector<ON_Line>&, std::vector<ON_3dPoint>& pts) const override { pts.push_back(target); }
};

class LoadGoal : public Goal {
public:
    ON_3dVector force;
    void project(const ON_3dPoint*, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i < start.size(); ++i) m[i] = force, w[i] = strength;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        for (size_t i = 0; i < start.size(); ++i) lines.emplace_back(p[i], p[i] + force);
    }
};

class FloorGoal : public Goal {
public:
    ON_Plane plane;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i < start.size(); ++i) {
            const double s = plane.DistanceTo(p[i]);
            m[i] = s < 0 ? plane.zaxis * -s : ON_3dVector::ZeroVector;
            w[i] = s < 0 ? strength : 0;
        }
    }
};

class LengthGoal : public Goal {
public:
    double rest = 0, lower = 0, upper = -1;
    bool inequality() const override { return lower < upper; }  // card 77J: a clamp
    bool splitsMove() const override { return true; }            // card 77J: half the correction each end
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        ON_3dVector d = p[1] - p[0];
        const double len = d.Length();
        double want = rest;
        if (lower < upper) {
            if (len < lower) want = lower;
            else if (len > upper) want = upper;
            else {
                m[0] = m[1] = ON_3dVector::ZeroVector;
                w[0] = w[1] = 0;
                return;
            }
        }
        if (len < 1e-12) d = ON_3dVector::XAxis;
        else d = d / len;
        m[0] = d * ((len - want) / 2);
        m[1] = -m[0];
        w[0] = w[1] = strength;
    }
    double residual(const ON_3dPoint* p) const override
    {
        const double len = p[0].DistanceTo(p[1]);
        if (lower < upper) return len < lower ? lower - len : len > upper ? len - upper : 0;
        return std::fabs(len - rest);
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override { lines.emplace_back(p[0], p[1]); }
};

class EqualLengthGoal : public Goal {
public:
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size() / 2;
        double avg = 0;
        for (size_t i = 0; i < n; ++i) avg += p[2 * i].DistanceTo(p[2 * i + 1]);
        avg /= double(std::max<size_t>(n, 1));
        for (size_t i = 0; i < n; ++i) {
            ON_3dVector d = p[2 * i + 1] - p[2 * i];
            const double len = d.Length();
            if (len > 1e-12) d = d / len;
            m[2 * i] = d * ((len - avg) / 2);
            m[2 * i + 1] = -m[2 * i];
            w[2 * i] = w[2 * i + 1] = strength;
        }
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        for (size_t i = 0; i + 1 < start.size(); i += 2) lines.emplace_back(p[i], p[i + 1]);
    }
};

class AngleGoal : public Goal {
public:
    double rest = 0;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        ON_3dVector da = p[1] - p[0], db = p[3] - p[2];
        for (int i = 0; i < 4; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = strength;
        if (!da.Unitize() || !db.Unitize()) return;
        ON_3dVector axis = ON_CrossProduct(da, db);
        if (!axis.Unitize()) {
            axis.PerpendicularTo(da);
            if (!axis.Unitize()) return;
        }
        const double now = std::acos(std::clamp(da * db, -1.0, 1.0));
        const double turn = (rest - now) / 2;
        // Each line turns about its middle: A away from B, B away from A, by half of what is missing each.
        auto spin = [&](int i, double ang) {
            const ON_3dPoint mid = (p[i] + p[i + 1]) / 2;
            m[i] = mid + rotated(p[i] - mid, axis, ang) - p[i];
            m[i + 1] = mid + rotated(p[i + 1] - mid, axis, ang) - p[i + 1];
        };
        spin(0, -turn);
        spin(2, turn);
    }
    double residual(const ON_3dPoint* p) const override
    {
        ON_3dVector da = p[1] - p[0], db = p[3] - p[2];
        if (!da.Unitize() || !db.Unitize()) return 0;
        return std::fabs(std::acos(std::clamp(da * db, -1.0, 1.0)) - rest);
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        lines.emplace_back(p[0], p[1]);
        lines.emplace_back(p[2], p[3]);
    }
};

// Points onto a shape fitted to them (plane, line, circle).
class FitGoal : public Goal {
public:
    enum class Shape { Plane, Line, Circle } shape = Shape::Plane;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        const ON_Plane pl = fitPlane(p, n);
        if (shape == Shape::Plane) {
            for (size_t i = 0; i < n; ++i) m[i] = pl.ClosestPointTo(p[i]) - p[i], w[i] = strength;
            return;
        }
        if (shape == Shape::Line) {
            const ON_Line line(pl.origin, pl.origin + pl.xaxis);
            for (size_t i = 0; i < n; ++i) m[i] = line.ClosestPointTo(p[i]) - p[i], w[i] = strength;
            return;
        }
        // The circle in the plane: the least-squares fit of x² + y² + Dx + Ey + F = 0 (Kåsa's method).
        double sxx = 0, sxy = 0, syy = 0, sx = 0, sy = 0, sxz = 0, syz = 0, sz = 0;
        std::vector<ON_2dPoint> q(n);
        for (size_t i = 0; i < n; ++i) {
            double u, v;
            pl.ClosestPointTo(p[i], &u, &v);
            q[i] = ON_2dPoint(u, v);
            const double z = u * u + v * v;
            sxx += u * u, sxy += u * v, syy += v * v, sx += u, sy += v, sxz += u * z, syz += v * z, sz += z;
        }
        ON_Matrix a(3, 3);
        a[0][0] = sxx, a[0][1] = sxy, a[0][2] = sx;
        a[1][0] = sxy, a[1][1] = syy, a[1][2] = sy;
        a[2][0] = sx, a[2][1] = sy, a[2][2] = double(n);
        double b[3] = {-sxz, -syz, -sz};
        // Solve the 3×3 by Cramer's rule.
        auto det = [](double m00, double m01, double m02, double m10, double m11, double m12, double m20, double m21, double m22) {
            return m00 * (m11 * m22 - m12 * m21) - m01 * (m10 * m22 - m12 * m20) + m02 * (m10 * m21 - m11 * m20);
        };
        const double d0 = det(a[0][0], a[0][1], a[0][2], a[1][0], a[1][1], a[1][2], a[2][0], a[2][1], a[2][2]);
        if (std::fabs(d0) < 1e-20) {
            for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
            return;
        }
        const double D = det(b[0], a[0][1], a[0][2], b[1], a[1][1], a[1][2], b[2], a[2][1], a[2][2]) / d0;
        const double E = det(a[0][0], b[0], a[0][2], a[1][0], b[1], a[1][2], a[2][0], b[2], a[2][2]) / d0;
        const ON_2dPoint c(-D / 2, -E / 2);
        double r = 0;
        for (const ON_2dPoint& x : q) r += x.DistanceTo(c);
        r /= double(std::max<size_t>(n, 1));
        for (size_t i = 0; i < n; ++i) {
            ON_2dVector d = q[i] - c;
            if (!d.Unitize()) d = ON_2dVector(1, 0);
            const ON_2dPoint t = c + d * r;
            m[i] = pl.PointAt(t.x, t.y) - p[i], w[i] = strength;
        }
    }
};

class OnCurveGoal : public Goal {
public:
    std::shared_ptr<const ON_Curve> curve;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        m[0] = curve->PointAt(dn::closestParameter(*curve, p[0])) - p[0];
        w[0] = strength;
    }
};

class OnPlaneGoal : public Goal {
public:
    ON_Plane plane;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        m[0] = plane.ClosestPointTo(p[0]) - p[0];
        w[0] = strength;
    }
};

class OnMeshGoal : public Goal {
public:
    std::shared_ptr<const ON_Mesh> mesh;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        ON_3dPoint best = p[0];
        double bestD = ON_DBL_MAX;
        const ON_Mesh& me = *mesh;
        for (int f = 0; f < me.m_F.Count(); ++f) {
            const ON_MeshFace& face = me.m_F[f];
            const int tris = face.IsQuad() ? 2 : 1;
            for (int t = 0; t < tris; ++t) {
                const int i0 = face.vi[0], i1 = face.vi[t == 0 ? 1 : 2], i2 = face.vi[t == 0 ? 2 : 3];
                const ON_3dPoint c = closestOnTriangle(p[0], me.Vertex(i0), me.Vertex(i1), me.Vertex(i2));
                const double d = c.DistanceTo(p[0]);
                if (d < bestD) bestD = d, best = c;
            }
        }
        m[0] = best - p[0];
        w[0] = strength;
    }
};

class CollideGoal : public Goal {
public:
    double radius = 1;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        std::vector<int> hits(n, 0);
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector;
        const double reach = 2 * radius;
        PointHash h;
        h.cell = std::max(reach, 1e-9);
        for (size_t i = 0; i < n; ++i) h.add(p[i], int(i));
        for (size_t i = 0; i < n; ++i)
            h.near(p[i], [&](int j) {
                if (j <= int(i)) return;
                ON_3dVector d = p[j] - p[i];
                const double len = d.Length();
                if (len >= reach) return;
                if (len < 1e-12) d = ON_3dVector::XAxis;
                else d = d / len;
                const ON_3dVector push = d * ((reach - len) / 2);
                m[i] -= push, m[j] += push;
                ++hits[i], ++hits[j];
            });
        for (size_t i = 0; i < n; ++i) {
            if (hits[i]) m[i] = m[i] / double(hits[i]);
            w[i] = hits[i] ? strength : 0;
        }
    }
};

// Three points of a rod: the middle one in line with the other two.
class RodGoal : public Goal {
public:
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const ON_3dVector off = p[1] - (p[0] + p[2]) / 2;
        // Straightens it while keeping the three points' centre: the middle moves by 2/3, the ends by 1/3 the other way.
        m[0] = off / 3, m[2] = off / 3, m[1] = -off * (2.0 / 3.0);
        w[0] = w[1] = w[2] = strength;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        lines.emplace_back(p[0], p[1]);
        lines.emplace_back(p[1], p[2]);
    }
};

class HingeGoal : public Goal {
public:
    double rest = 0;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        ON_3dVector e = p[1] - p[0];
        m[0] = m[1] = m[2] = m[3] = ON_3dVector::ZeroVector;
        w[0] = w[1] = 0;
        w[2] = w[3] = strength;
        if (!e.Unitize()) return;
        double diff = rest - dihedral(p);
        while (diff > ON_PI) diff -= 2 * ON_PI;
        while (diff < -ON_PI) diff += 2 * ON_PI;
        // Turning the tip d about the hinge by α turns the angle by +α, the tip c by α turns it by −α.
        m[2] = p[0] + rotated(p[2] - p[0], e, -diff / 2) - p[2];
        m[3] = p[0] + rotated(p[3] - p[0], e, diff / 2) - p[3];
    }
    double residual(const ON_3dPoint* p) const override
    {
        double diff = rest - dihedral(p);
        while (diff > ON_PI) diff -= 2 * ON_PI;
        while (diff < -ON_PI) diff += 2 * ON_PI;
        return std::fabs(diff);
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        lines.emplace_back(p[0], p[1]);
        lines.emplace_back(p[0], p[2]), lines.emplace_back(p[1], p[2]);
        lines.emplace_back(p[0], p[3]), lines.emplace_back(p[1], p[3]);
    }
};

// A vertex towards a weighted average of its neighbours (point 0 is the vertex, 1.. its ring). Cotangent weights
// (Pinkall & Polthier, 1993) give a minimal surface; even weights a smoothing.
class RingGoal : public Goal {
public:
    bool cotangent = false;
    std::vector<std::array<int, 3>> tris;  // the triangles round the vertex, (0, j, k), local indices
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        std::vector<double> wt(n, cotangent ? 0.0 : 1.0);
        if (cotangent) {
            auto cot = [](const ON_3dVector& a, const ON_3dVector& b) {
                const double s = ON_CrossProduct(a, b).Length();
                return s < 1e-12 ? 0.0 : (a * b) / s;
            };
            for (const auto& t : tris) {
                // The angle at k is across the edge 0-j, the angle at j across 0-k.
                wt[t[1]] += 0.5 * cot(p[0] - p[t[2]], p[t[1]] - p[t[2]]);
                wt[t[2]] += 0.5 * cot(p[0] - p[t[1]], p[t[2]] - p[t[1]]);
            }
        }
        ON_3dVector sum(0, 0, 0);
        double total = 0;
        for (size_t j = 1; j < n; ++j) {
            const double x = std::max(wt[j], 0.0);
            sum += (p[j] - p[0]) * x;
            total += x;
        }
        if (total <= 1e-12) return;
        m[0] = sum / total;
        w[0] = strength;
    }
};

class PressureGoal : public Goal {
public:
    double pressure = 0;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        // The face's area times its normal: half the cross product of its diagonals (of its two edges for a triangle).
        const ON_3dVector a = n == 4 ? ON_CrossProduct(p[2] - p[0], p[3] - p[1]) / 2 : ON_CrossProduct(p[1] - p[0], p[2] - p[0]) / 2;
        for (size_t i = 0; i < n; ++i) m[i] = a * (pressure / double(n)), w[i] = strength;
    }
};

class WindGoal : public Goal {
public:
    ON_3dVector wind;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        const ON_3dVector a = n == 4 ? ON_CrossProduct(p[2] - p[0], p[3] - p[1]) / 2 : ON_CrossProduct(p[1] - p[0], p[2] - p[0]) / 2;
        const double len = a.Length();
        // The wind's part along the face's normal, over the face's area: (wind . n) n |a| = (wind . a) a / |a|.
        const ON_3dVector f = len > 1e-12 ? a * ((wind * a) / len) : ON_3dVector::ZeroVector;
        for (size_t i = 0; i < n; ++i) m[i] = f / double(n), w[i] = strength;
    }
};

class VolumeGoal : public Goal {
public:
    double target = 0;
    std::vector<std::array<int, 3>> tris;  // local indices
    static double volumeOf(const ON_3dPoint* p, const std::vector<std::array<int, 3>>& tris)
    {
        double v = 0;
        for (const auto& t : tris) v += ON_3dVector(p[t[0]]) * ON_CrossProduct(ON_3dVector(p[t[1]]), ON_3dVector(p[t[2]]));
        return v / 6;
    }
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        std::vector<ON_3dVector> g(n, ON_3dVector::ZeroVector);
        for (const auto& t : tris) {
            const ON_3dVector a(p[t[0]]), b(p[t[1]]), c(p[t[2]]);
            g[t[0]] += ON_CrossProduct(b, c) / 6;
            g[t[1]] += ON_CrossProduct(c, a) / 6;
            g[t[2]] += ON_CrossProduct(a, b) / 6;
        }
        double gg = 0;
        for (const auto& x : g) gg += x * x;
        const double lambda = gg > 1e-24 ? (target - volumeOf(p, tris)) / gg : 0;
        for (size_t i = 0; i < n; ++i) m[i] = g[i] * lambda, w[i] = strength;
    }
};

class GrabGoal : public Goal {
public:
    ON_3dPoint target;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        m[0] = target - p[0];
        w[0] = strength;
    }
};

template <class G>
std::shared_ptr<G> make(const char* kind, double strength)
{
    auto g = std::make_shared<G>();
    g->kind = kind;
    g->strength = positive(strength);
    return g;
}

ON_3dPoint vertexAt(const ON_Mesh& m, int topVertex)
{
    const ON_MeshTopology& top = m.Topology();
    return m.Vertex(top.m_topv[topVertex].m_vi[0]);
}

// A mesh face's corners as topology vertices (3 or 4).
std::vector<int> faceCorners(const ON_Mesh& m, int f)
{
    const ON_MeshTopology& top = m.Topology();
    const ON_MeshFace& face = m.m_F[f];
    std::vector<int> c = {top.m_topv_map[face.vi[0]], top.m_topv_map[face.vi[1]], top.m_topv_map[face.vi[2]]};
    if (face.IsQuad()) c.push_back(top.m_topv_map[face.vi[3]]);
    return c;
}

}  // namespace

void Goal::show(const ON_3dPoint* p, std::vector<ON_Line>&, std::vector<ON_3dPoint>& points) const
{
    for (size_t i = 0; i < start.size(); ++i) points.push_back(p[i]);
}

double Goal::residual(const ON_3dPoint* p) const
{
    if (force) return 0;
    std::vector<ON_3dVector> m(start.size(), ON_3dVector::ZeroVector);
    std::vector<double> w(start.size(), 0);
    project(p, m.data(), w.data());
    double most = 0;
    for (size_t i = 0; i < start.size(); ++i)
        if (w[i] > 0 && m[i].IsValid()) most = std::max(most, m[i].Length());
    return most;
}

bool GoalObject::GetBBox(double* boxmin, double* boxmax, bool grow) const
{
    if (!goal || goal->start.empty()) return false;
    return ON_GetPointListBoundingBox(3, false, int(goal->start.size()), 3, &goal->start[0].x, boxmin, boxmax, grow);
}

GoalPtr goalOf(const ON_Geometry* g)
{
    const auto* o = dynamic_cast<const GoalObject*>(g);
    return o ? o->goal : nullptr;
}

GoalPtr anchor(const ON_3dPoint& p, const ON_3dPoint& target, double strength, bool hard)
{
    auto g = make<AnchorGoal>("Anchor", strength);
    g->start = {p};
    g->target = target;
    g->hard = hard;
    return g;
}

GoalPtr anchorXYZ(const ON_3dPoint& p, bool x, bool y, bool z, double strength, bool hard)
{
    auto g = make<AnchorGoal>("Anchor XYZ", strength);
    g->start = {p};
    g->target = p;
    g->lock[0] = x, g->lock[1] = y, g->lock[2] = z;
    g->hard = hard;
    return g;
}

GoalPtr load(const std::vector<ON_3dPoint>& pts, const ON_3dVector& force, double strength)
{
    auto g = make<LoadGoal>("Load", strength);
    g->Goal::force = true;
    g->start = pts;
    g->force = force;
    return g;
}

GoalPtr floorGoal(const std::vector<ON_3dPoint>& pts, const ON_Plane& plane, double strength, bool hard)
{
    auto g = make<FloorGoal>("Ground", strength);
    g->start = pts;
    g->plane = plane;
    g->plane.UpdateEquation();
    g->hard = hard;
    return g;
}

GoalPtr length(const ON_Line& line, double rest, double lower, double upper, double strength, std::shared_ptr<const ON_Geometry> source)
{
    auto g = make<LengthGoal>("Length", strength);
    g->start = {line.from, line.to};
    g->rest = rest >= 0 ? rest : line.Length();
    if (lower >= 0 && upper > lower) g->lower = lower, g->upper = upper;
    g->source = std::move(source);
    return g;
}

GoalPtr equalLength(const std::vector<ON_Line>& lines, double strength)
{
    auto g = make<EqualLengthGoal>("Equal Length", strength);
    for (const ON_Line& l : lines) g->start.push_back(l.from), g->start.push_back(l.to);
    return g;
}

GoalPtr angle(const ON_Line& a, const ON_Line& b, double rest, double strength)
{
    auto g = make<AngleGoal>("Angle", strength);
    g->start = {a.from, a.to, b.from, b.to};
    if (rest < 0) {
        ON_3dVector da = a.Direction(), db = b.Direction();
        da.Unitize(), db.Unitize();
        rest = std::acos(std::clamp(da * db, -1.0, 1.0));
    }
    g->rest = rest;
    return g;
}

GoalPtr volume(std::shared_ptr<const ON_Mesh> mesh, double target, double strength)
{
    if (!mesh) return nullptr;
    const ON_MeshTopology& top = mesh->Topology();
    auto g = make<VolumeGoal>("Volume", strength);
    for (int i = 0; i < top.m_topv.Count(); ++i) g->start.push_back(vertexAt(*mesh, i));
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const std::vector<int> c = faceCorners(*mesh, f);
        g->tris.push_back({c[0], c[1], c[2]});
        if (c.size() == 4) g->tris.push_back({c[0], c[2], c[3]});
    }
    g->target = target > 0 ? target : std::fabs(VolumeGoal::volumeOf(g->start.data(), g->tris));
    // A mesh whose faces point inwards has a negative volume; keep its sign.
    if (VolumeGoal::volumeOf(g->start.data(), g->tris) < 0) g->target = -g->target;
    g->source = mesh;
    return g;
}

GoalPtr coplanar(const std::vector<ON_3dPoint>& pts, double strength)
{
    auto g = make<FitGoal>("Co-planar", strength);
    g->start = pts;
    g->shape = FitGoal::Shape::Plane;
    return g;
}

GoalPtr colinear(const std::vector<ON_3dPoint>& pts, double strength)
{
    auto g = make<FitGoal>("Co-linear", strength);
    g->start = pts;
    g->shape = FitGoal::Shape::Line;
    return g;
}

GoalPtr cocircular(const std::vector<ON_3dPoint>& pts, double strength)
{
    auto g = make<FitGoal>("Co-circular", strength);
    g->start = pts;
    g->shape = FitGoal::Shape::Circle;
    return g;
}

GoalPtr onCurve(const ON_3dPoint& p, std::shared_ptr<const ON_Curve> curve, double strength, bool hard)
{
    if (!curve) return nullptr;
    auto g = make<OnCurveGoal>("On Curve", strength);
    g->start = {p};
    g->curve = std::move(curve);
    g->hard = hard;
    return g;
}

GoalPtr onPlane(const ON_3dPoint& p, const ON_Plane& plane, double strength, bool hard)
{
    auto g = make<OnPlaneGoal>("On Plane", strength);
    g->start = {p};
    g->plane = plane;
    g->plane.UpdateEquation();
    g->hard = hard;
    return g;
}

GoalPtr onMesh(const ON_3dPoint& p, std::shared_ptr<const ON_Mesh> mesh, double strength, bool hard)
{
    if (!mesh) return nullptr;
    auto g = make<OnMeshGoal>("On Mesh", strength);
    g->start = {p};
    g->mesh = std::move(mesh);
    g->hard = hard;
    return g;
}

GoalPtr sphereCollide(const std::vector<ON_3dPoint>& pts, double radius, double strength)
{
    auto g = make<CollideGoal>("Sphere Collide", strength);
    g->start = pts;
    g->radius = std::max(radius, 0.0);
    return g;
}

GoalPtr rod(const std::vector<ON_3dPoint>& pts, double strength, std::shared_ptr<const ON_Geometry> source)
{
    if (pts.size() != 3) return nullptr;
    auto g = make<RodGoal>("Rod", strength);
    g->start = pts;
    g->source = std::move(source);
    return g;
}

GoalPtr hinge(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d, double rest, double strength)
{
    auto g = make<HingeGoal>("Hinge", strength);
    g->start = {a, b, c, d};
    g->rest = rest < 0 ? dihedral(g->start.data()) : rest;
    return g;
}

class ShowGoal : public Goal {
public:
    void project(const ON_3dPoint*, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i < start.size(); ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
    }
};

std::vector<ON_3dPoint> pointsOf(const ON_Geometry& g)
{
    std::vector<ON_3dPoint> out;
    if (const auto* p = ON_Point::Cast(&g)) out.push_back(p->point);
    else if (const auto* pc = ON_PointCloud::Cast(&g))
        for (int i = 0; i < pc->m_P.Count(); ++i) out.push_back(pc->m_P[i]);
    else if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& top = m->Topology();
        for (int i = 0; i < top.m_topv.Count(); ++i) out.push_back(vertexAt(*m, i));
    } else if (const auto* pl = ON_PolylineCurve::Cast(&g)) {
        for (int i = 0; i < pl->m_pline.Count(); ++i) out.push_back(pl->m_pline[i]);
        if (pl->IsClosed() && out.size() > 1) out.pop_back();
    } else if (const auto* l = ON_LineCurve::Cast(&g)) out = {l->m_line.from, l->m_line.to};
    else if (const auto* nc = ON_NurbsCurve::Cast(&g))
        for (int i = 0; i < nc->CVCount(); ++i) {
            ON_3dPoint q;
            nc->GetCV(i, q);
            out.push_back(q);
        }
    else if (const auto* c = ON_Curve::Cast(&g)) {
        ON_NurbsCurve n;
        if (c->GetNurbForm(n)) return pointsOf(n);
    }
    return out;
}

GoalPtr showGoal(std::shared_ptr<const ON_Geometry> shape)
{
    if (!shape) return nullptr;
    auto g = make<ShowGoal>("Show", 0);
    g->start = pointsOf(*shape);
    g->source = std::move(shape);
    return g;
}

GoalPtr grab(const ON_3dPoint& p, const ON_3dPoint& target)
{
    auto g = make<GrabGoal>("Grab", 1000);
    g->start = {p};
    g->target = target;
    return g;
}

// ---- goals made per face or per vertex of a mesh (used by the nodes)
std::vector<GoalPtr> meshGoals(const std::string& what, std::shared_ptr<const ON_Mesh> mesh, double value, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    const ON_MeshTopology& top = mesh->Topology();
    if (what == "Planarize" || what == "Pressure") {
        for (int f = 0; f < mesh->m_F.Count(); ++f) {
            const std::vector<int> c = faceCorners(*mesh, f);
            if (what == "Planarize" && c.size() < 4) continue;
            std::shared_ptr<Goal> g;
            if (what == "Planarize") g = make<FitGoal>("Planarize", strength);
            else {
                auto p = make<PressureGoal>("Pressure", strength);
                p->force = true;
                p->pressure = value;
                g = p;
            }
            for (int v : c) g->start.push_back(vertexAt(*mesh, v));
            g->source = mesh;
            out.push_back(g);
        }
        return out;
    }
    // Smooth and Soap Film: one goal per inner vertex, with its ring.
    const bool cot = what == "Soap Film";
    std::vector<bool> naked(top.m_topv.Count(), false);
    for (int e = 0; e < top.m_tope.Count(); ++e)
        if (top.m_tope[e].m_topf_count < 2) naked[top.m_tope[e].m_topvi[0]] = naked[top.m_tope[e].m_topvi[1]] = true;
    std::vector<std::vector<std::array<int, 3>>> ringTris(top.m_topv.Count());
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const std::vector<int> c = faceCorners(*mesh, f);
        std::vector<std::array<int, 3>> ts = {{c[0], c[1], c[2]}};
        if (c.size() == 4) ts.push_back({c[0], c[2], c[3]});
        for (const auto& t : ts)
            for (int k = 0; k < 3; ++k) ringTris[t[k]].push_back({t[k], t[(k + 1) % 3], t[(k + 2) % 3]});
    }
    for (int v = 0; v < top.m_topv.Count(); ++v) {
        if (naked[v]) continue;
        auto g = make<RingGoal>(cot ? "Soap Film" : "Smooth", strength);
        g->cotangent = cot;
        std::map<int, int> local = {{v, 0}};
        g->start.push_back(vertexAt(*mesh, v));
        auto loc = [&](int tv) {
            const auto it = local.find(tv);
            if (it != local.end()) return it->second;
            const int i = int(g->start.size());
            local[tv] = i;
            g->start.push_back(vertexAt(*mesh, tv));
            return i;
        };
        if (cot)
            for (const auto& t : ringTris[v]) g->tris.push_back({0, loc(t[1]), loc(t[2])});
        else {
            const ON_MeshTopologyVertex& tv = top.m_topv[v];
            for (int k = 0; k < tv.m_tope_count; ++k) {
                const ON_MeshTopologyEdge& e = top.m_tope[tv.m_topei[k]];
                loc(e.m_topvi[0] == v ? e.m_topvi[1] : e.m_topvi[0]);
            }
        }
        if (g->start.size() < 2) continue;
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

std::vector<GoalPtr> windGoals(std::shared_ptr<const ON_Mesh> mesh, const ON_3dVector& wind, double strength)
{
    std::vector<GoalPtr> out;
    if (!mesh) return out;
    for (int f = 0; f < mesh->m_F.Count(); ++f) {
        const std::vector<int> c = faceCorners(*mesh, f);
        auto g = make<WindGoal>("Wind", strength);
        g->force = true;
        g->wind = wind;
        for (int v : c) g->start.push_back(vertexAt(*mesh, v));
        g->source = mesh;
        out.push_back(g);
    }
    return out;
}

MeshSprings meshSprings(std::shared_ptr<const ON_Mesh> mesh, double factor, double strength)
{
    MeshSprings s;
    if (!mesh) return s;
    const ON_MeshTopology& top = mesh->Topology();
    std::vector<int> nakedEdges(top.m_topv.Count(), 0);
    std::vector<std::vector<int>> nakedNext(size_t(top.m_topv.Count()));  // the other ends of a vertex's naked edges
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& te = top.m_tope[e];
        const ON_Line line(vertexAt(*mesh, te.m_topvi[0]), vertexAt(*mesh, te.m_topvi[1]));
        s.lines.push_back(line);
        s.goals.push_back(length(line, line.Length() * (factor >= 0 ? factor : 1), -1, -1, strength, mesh));
        if (te.m_topf_count < 2) {
            ++nakedEdges[te.m_topvi[0]], ++nakedEdges[te.m_topvi[1]];
            nakedNext[size_t(te.m_topvi[0])].push_back(te.m_topvi[1]);
            nakedNext[size_t(te.m_topvi[1])].push_back(te.m_topvi[0]);
        }
    }
    for (int v = 0; v < top.m_topv.Count(); ++v) {
        if (!nakedEdges[v]) continue;
        s.naked.push_back(vertexAt(*mesh, v));
        // A corner: on the edge with only two edges in all (a quad grid's corners), or (card 77H: a triangulated grid's
        // corners have a diagonal too, so only two were found) where the naked edge turns by 30 degrees or more.
        bool corner = top.m_topv[v].m_tope_count == 2;
        if (!corner && nakedNext[size_t(v)].size() == 2) {
            const ON_3dPoint p = vertexAt(*mesh, v);
            ON_3dVector a = vertexAt(*mesh, nakedNext[size_t(v)][0]) - p, b = vertexAt(*mesh, nakedNext[size_t(v)][1]) - p;
            if (a.Unitize() && b.Unitize()) corner = a * b > std::cos(150.0 * ON_PI / 180.0);
        }
        if (corner) s.corners.push_back(vertexAt(*mesh, v));
    }
    return s;
}

// ---- the solver

void Solver::setup(std::vector<GoalPtr> goals, const Settings& s, const Solver* previous)
{
    m_settings = s;
    m_goals.clear();
    for (auto& g : goals)
        if (g && !g->start.empty()) m_goals.push_back(std::move(g));
    m_index.assign(m_goals.size(), {});
    m_start.clear();
    PointHash h;
    h.cell = std::max(s.tolerance, 1e-9) * 2;
    for (size_t gi = 0; gi < m_goals.size(); ++gi)
        for (const ON_3dPoint& p : m_goals[gi]->start) {
            int found = -1;
            if (m_goals[gi]->kind != "Sphere Collide")  // colliding points stay apart even when they start together
                h.near(p, [&](int i) {
                    if (found < 0 && m_start[i].DistanceTo(p) <= s.tolerance) found = i;
                });
            if (found < 0) {
                found = int(m_start.size());
                m_start.push_back(p);
                h.add(p, found);
            }
            m_index[gi].push_back(found);
        }
    m_pos = m_start;
    m_vel.assign(m_pos.size(), ON_3dVector::ZeroVector);
    m_softWeight.assign(m_pos.size(), 0);
    for (size_t gi = 0; gi < m_goals.size(); ++gi)
        if (!m_goals[gi]->hard)
            for (int i : m_index[gi]) m_softWeight[size_t(i)] += std::max(m_goals[gi]->strength, 0.0);
    m_iterations = 0;
    m_atRest = false;
    m_grabs.clear();
    if (previous && previous->m_start.size() == m_start.size()) {
        bool same = true;
        for (size_t i = 0; same && i < m_start.size(); ++i) same = previous->m_start[i].DistanceTo(m_start[i]) <= s.tolerance;
        if (same) {
            m_pos = previous->m_pos;
            m_vel = previous->m_vel;
            m_iterations = previous->m_iterations;
            m_grabs = previous->m_grabs;
        }
    }
}

void Solver::reset()
{
    m_pos = m_start;
    m_vel.assign(m_pos.size(), ON_3dVector::ZeroVector);
    m_iterations = 0;
    m_atRest = false;
}

double Solver::step()
{
    const size_t n = m_pos.size();
    std::vector<ON_3dVector> sum(n, ON_3dVector::ZeroVector);
    std::vector<double> total(n, 0);
    std::vector<ON_3dPoint> p;
    std::vector<ON_3dVector> m;
    std::vector<double> w;
    auto gather = [&](size_t gi) {
        const std::vector<int>& idx = m_index[gi];
        p.resize(idx.size()), m.assign(idx.size(), ON_3dVector::ZeroVector), w.assign(idx.size(), 0);
        for (size_t i = 0; i < idx.size(); ++i) p[i] = m_pos[idx[i]];
        m_goals[gi]->project(p.data(), m.data(), w.data());
    };
    const std::vector<ON_3dPoint> before = m_pos;
    // Card 77J: the particles an acting inequality goal holds this iteration (they carry no momentum).
    std::vector<char> limited(n, 0);
    auto markLimited = [&](size_t gi) {
        if (!m_goals[gi]->inequality()) return;
        const std::vector<int>& idx = m_index[gi];
        for (size_t i = 0; i < idx.size(); ++i)
            if (w[i] > 0 && m[i].IsValid() && m[i].Length() > 0) limited[size_t(idx[i])] = 1;
    };
    auto rampOf = [&](size_t gi) {
        // Card 72D: a goal with a ramp comes in gradually over its first iterations.
        const int ramp = m_goals[gi]->ramp;
        return ramp > 0 ? std::min(1.0, double(m_iterations + 1) / double(ramp)) : 1.0;
    };
    std::vector<ON_3dVector> moved(n, ON_3dVector::ZeroVector);  // the goals' move this iteration, momentum aside
    if (m_settings.method == Method::GaussSeidel && m_softWeight.size() == n) {
        // Card 77J: one particle after another, each moved at once to the weighted mean of what its goals want, read
        // from where the particles before it have just gone. The same balance as Average (each particle's goals'
        // weighted moves add to nothing), reached in fewer iterations; a goal is evaluated once for each of its points.
        constexpr double kOverRelax = 1.5;
        std::vector<std::vector<std::pair<size_t, size_t>>> goalsOf(n);  // particle -> (goal, its place in the goal)
        for (size_t gi = 0; gi < m_goals.size(); ++gi) {
            if (m_goals[gi]->hard) continue;
            const std::vector<int>& idx = m_index[gi];
            for (size_t i = 0; i < idx.size(); ++i)
                if (idx[i] >= 0 && size_t(idx[i]) < n) goalsOf[size_t(idx[i])].push_back({gi, i});
        }
        std::vector<std::vector<const Grab*>> grabsOf(n);
        for (const Grab& g : m_grabs)
            if (g.particle >= 0 && g.particle < int(n)) grabsOf[size_t(g.particle)].push_back(&g);
        for (size_t k = 0; k < n; ++k) {
            ON_3dVector s(0, 0, 0);
            double t = 0;
            for (const auto& [gi, i] : goalsOf[k]) {
                gather(gi);
                if (!(w[i] > 0) || !m[i].IsValid()) continue;
                if (m_goals[gi]->inequality() && m[i].Length() > 0) limited[k] = 1;
                double gain = 1;
                if (m_goals[gi]->splitsMove()) {
                    const double mine = m[i] * m[i];
                    double all = 0;
                    for (const ON_3dVector& x : m)
                        if (x.IsValid()) all += x * x;
                    if (mine > 1e-300) gain = std::min(all / mine, double(m.size()));
                }
                // The balance is Average's (the goals' weighted moves add to nothing); a point moving alone changes a
                // shared move by only 1/gain of its own step, so the step that meets the balance divides by w / gain.
                s += m[i] * (w[i] * rampOf(gi));
                t += w[i] / gain;
            }
            for (const Grab* g : grabsOf[k]) {
                const double hw = std::max(g->strength, 0.0);
                s += (g->target - m_pos[k]) * hw;
                t += hw;
            }
            if (!(t > 0)) continue;
            // Over-relaxed (SOR) in place of momentum: the same rest, reached sooner; a particle an inequality goal
            // holds moves only to the bound.
            const ON_3dVector d = (s / t) * (limited[k] ? 1.0 : kOverRelax);
            m_pos[k] += d;
            moved[k] += d;
        }
    } else {
        // The soft goals, averaged per particle.
        for (size_t gi = 0; gi < m_goals.size(); ++gi) {
            if (m_goals[gi]->hard) continue;
            gather(gi);
            markLimited(gi);
            const std::vector<int>& idx = m_index[gi];
            const double f = rampOf(gi);
            for (size_t i = 0; i < idx.size(); ++i)
                if (w[i] > 0 && m[i].IsValid()) sum[idx[i]] += m[i] * (w[i] * f), total[idx[i]] += w[i];
        }
        for (const Grab& g : m_grabs)
            if (g.particle >= 0 && g.particle < int(n)) {
                const double hw = std::max(g.strength, 0.0);
                sum[size_t(g.particle)] += (g.target - m_pos[size_t(g.particle)]) * hw;
                total[size_t(g.particle)] += hw;
            }
        for (size_t i = 0; i < n; ++i) moved[i] = total[i] > 0 ? sum[i] / total[i] : ON_3dVector::ZeroVector;
    }
    const bool alreadyMoved = m_settings.method == Method::GaussSeidel && m_softWeight.size() == n;
    // Each particle moves by the goals' moves and, as momentum, part of its last step, but only while the goals still
    // pull it on that way: when they pull it back (or not at all) its velocity is dropped. So it speeds up along a long
    // way to go and does not swing past where the goals want it (a restart per particle).
    const double mom = std::clamp(m_settings.momentum, 0.0, 0.995);
    for (size_t i = 0; i < n; ++i) {
        const ON_3dVector& d = moved[i];
        // Card 72D: a goal met to rounding (its move a billionth of the velocity) does not keep the particle going either.
        // Card 77J: nor does an inequality goal acting on it (it would carry the point past the bound).
        if (limited[i] || d * m_vel[i] <= 0 || d.Length() <= 1e-9 * m_vel[i].Length()) m_vel[i] = ON_3dVector::ZeroVector;
        if (alreadyMoved) continue;  // Gauss-Seidel: over-relaxation stands in for momentum
        m_pos[i] += d + m_vel[i] * mom;
    }
    // The hard goals, applied directly, one after another (twice, so ones sharing a particle settle).
    for (int pass = 0; pass < 2; ++pass)
        for (size_t gi = 0; gi < m_goals.size(); ++gi) {
            if (!m_goals[gi]->hard) continue;
            gather(gi);
            const std::vector<int>& idx = m_index[gi];
            for (size_t i = 0; i < idx.size(); ++i)
                if (w[i] > 0 && m[i].IsValid()) m_pos[idx[i]] += m[i];
        }
    double most = 0;
    for (size_t i = 0; i < n; ++i) {
        if (!m_pos[i].IsValid()) m_pos[i] = before[i];  // never let a bad goal throw a particle to infinity
        m_vel[i] = m_pos[i] - before[i];
        most = std::max(most, m_vel[i].Length());
    }
    ++m_iterations;
    m_atRest = most < m_settings.threshold && m_grabs.empty();
    return most;
}

int Solver::run(int most)
{
    int ran = 0;
    while (ran < most) {
        step();
        ++ran;
        if (m_atRest) break;
    }
    return ran;
}

bool Solver::diverged() const
{
    if (m_start.empty()) return false;
    ON_BoundingBox box;
    for (const ON_3dPoint& p : m_start) box.Set(p, box.IsValid());
    const double size = std::max(box.Diagonal().Length(), 1.0);
    const ON_3dPoint mid = box.Center();
    for (const ON_3dPoint& p : m_pos)
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || p.DistanceTo(mid) > 1e6 * size) return true;
    return false;
}

double Solver::energy() const
{
    double e = 0;
    std::vector<ON_3dPoint> p;
    std::vector<ON_3dVector> m;
    std::vector<double> w;
    for (size_t gi = 0; gi < m_goals.size(); ++gi) {
        const std::vector<int>& idx = m_index[gi];
        p.resize(idx.size()), m.assign(idx.size(), ON_3dVector::ZeroVector), w.assign(idx.size(), 0);
        for (size_t i = 0; i < idx.size(); ++i) p[i] = m_pos[idx[i]];
        m_goals[gi]->project(p.data(), m.data(), w.data());
        // A load, a pressure and wind always push; they are not goals that can be met (card N-F: pressure and wind left out
        // like a load). What remains at rest under such a push is the springs stretched to balance it.
        const std::string& kind = m_goals[gi]->kind;
        if (m_goals[gi]->force || kind == "Load" || kind == "Pressure" || kind == "Wind") continue;
        for (size_t i = 0; i < idx.size(); ++i) e += w[i] * (m[i] * m[i]);
    }
    return e;
}

void Solver::hold(int particle, const ON_3dPoint& target)
{
    m_grabs.clear();
    grab(particle, target);
}

int Solver::grab(int particle, const ON_3dPoint& target, double strength)
{
    if (particle < 0 || particle >= int(m_pos.size())) return -1;
    m_atRest = false;
    for (size_t i = 0; i < m_grabs.size(); ++i)
        if (m_grabs[i].particle == particle) {
            m_grabs[i].target = target, m_grabs[i].strength = strength;
            return int(i);
        }
    m_grabs.push_back({particle, target, strength});
    return int(m_grabs.size()) - 1;
}

void Solver::moveGrab(int index, const ON_3dPoint& target)
{
    if (index < 0 || index >= int(m_grabs.size())) return;
    m_grabs[size_t(index)].target = target;
    m_atRest = false;
}

void Solver::releaseGrab(int index)
{
    if (index < 0 || index >= int(m_grabs.size())) return;
    m_grabs.erase(m_grabs.begin() + index);
    m_atRest = false;
}

RunReport Solver::solve(const RunLimit& limit)
{
    RunReport r;
    const auto t0 = std::chrono::steady_clock::now();
    const long long most = std::max<long long>(limit.steps, 0);
    r.stoppedBy = "steps";
    while (r.iterations < most) {
        r.lastMove = step();
        ++r.iterations;
        if (r.lastMove < m_settings.threshold) {  // at rest (a held particle has stopped moving too)
            r.stoppedBy = "rest";
            break;
        }
        if ((r.iterations & 15) == 0) {
            if (diverged()) {
                r.stoppedBy = "diverged";
                break;
            }
            if (limit.seconds > 0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() >= limit.seconds) {
                r.stoppedBy = "time";
                break;
            }
            if (limit.stop && limit.stop()) {
                r.stoppedBy = "stop";
                break;
            }
        }
    }
    if (r.stoppedBy == "steps" && diverged()) r.stoppedBy = "diverged";
    return r;
}

std::vector<Residual> Solver::residuals() const
{
    std::vector<Residual> out;
    std::map<std::string, size_t> at;
    std::vector<double> sums;
    std::vector<ON_3dPoint> p;
    for (size_t gi = 0; gi < m_goals.size(); ++gi) {
        const Goal& g = *m_goals[gi];
        if (g.force) continue;
        p.clear();
        for (int i : m_index[gi]) p.push_back(m_pos[size_t(i)]);
        const double r = g.residual(p.data());
        auto [it, fresh] = at.emplace(g.kind, out.size());
        if (fresh) out.push_back({g.kind, 0, 0, 0}), sums.push_back(0);
        Residual& x = out[it->second];
        ++x.goals;
        if (std::isfinite(r)) x.max = std::max(x.max, r), sums[it->second] += r;
    }
    for (size_t i = 0; i < out.size(); ++i) out[i].mean = out[i].goals ? sums[i] / out[i].goals : 0;
    return out;
}

double Solver::worstResidual() const
{
    double w = 0;
    for (const Residual& r : residuals()) w = std::max(w, r.max);
    return w;
}

void Solver::addGoal(GoalPtr g)
{
    if (!g || g->start.empty()) return;
    std::vector<int> idx;
    for (const ON_3dPoint& p : g->start) {
        int found = -1;
        double best = m_settings.tolerance;
        for (size_t i = 0; i < m_start.size(); ++i) {
            const double d = m_start[i].DistanceTo(p);
            if (d <= best) best = d, found = int(i);
        }
        if (found < 0) {
            found = int(m_start.size());
            m_start.push_back(p), m_pos.push_back(p), m_vel.push_back(ON_3dVector::ZeroVector), m_softWeight.push_back(0);
        }
        idx.push_back(found);
    }
    if (!g->hard)  // card 77J: the Gauss-Seidel weights
        for (int i : idx)
            if (size_t(i) < m_softWeight.size()) m_softWeight[size_t(i)] += std::max(g->strength, 0.0);
    m_goals.push_back(std::move(g));
    m_index.push_back(std::move(idx));
    m_atRest = false;
}

int Solver::nearest(const ON_Line& ray, double radius) const
{
    int best = -1;
    double bestT = ON_DBL_MAX;
    for (size_t i = 0; i < m_pos.size(); ++i) {
        double t;
        if (!ray.ClosestPointTo(m_pos[i], &t)) continue;
        if (ray.PointAt(t).DistanceTo(m_pos[i]) > radius) continue;
        if (t < bestT) bestT = t, best = int(i);  // the one nearest the eye
    }
    return best;
}

std::vector<std::shared_ptr<ON_Geometry>> Solver::shapes() const
{
    std::vector<std::shared_ptr<ON_Geometry>> out;
    std::vector<const ON_Geometry*> seen;
    PointHash h;
    h.cell = std::max(m_settings.tolerance, 1e-9) * 2;
    for (size_t i = 0; i < m_start.size(); ++i) h.add(m_start[i], int(i));
    auto moved = [&](const ON_3dPoint& p) {
        int found = -1;
        double best = ON_DBL_MAX;
        h.near(p, [&](int i) {
            const double d = m_start[i].DistanceTo(p);
            if (d <= m_settings.tolerance && d < best) best = d, found = i;
        });
        return found < 0 ? p : m_pos[found];
    };
    for (const GoalPtr& g : m_goals) {
        const ON_Geometry* src = g->source.get();
        if (!src || std::find(seen.begin(), seen.end(), src) != seen.end()) continue;
        seen.push_back(src);
        if (const auto* mesh = ON_Mesh::Cast(src)) {
            auto m = std::make_shared<ON_Mesh>(*mesh);
            const bool dbl = m->HasDoublePrecisionVertices();
            for (int i = 0; i < m->m_V.Count(); ++i) {
                const ON_3dPoint p = moved(mesh->Vertex(i));
                m->SetVertex(i, p);
                if (dbl) m->m_dV[i] = p;
            }
            m->m_FN.Destroy();
            m->m_N.Destroy();
            m->ComputeFaceNormals();
            m->ComputeVertexNormals();
            m->InvalidateBoundingBoxes();
            out.push_back(m);
        } else if (const auto* pc = ON_PolylineCurve::Cast(src)) {
            auto c = std::make_shared<ON_PolylineCurve>(*pc);
            for (int i = 0; i < c->m_pline.Count(); ++i) c->m_pline[i] = moved(pc->m_pline[i]);
            out.push_back(c);
        } else if (const auto* lc = ON_LineCurve::Cast(src)) {
            out.push_back(std::make_shared<ON_LineCurve>(moved(lc->m_line.from), moved(lc->m_line.to)));
        } else if (const auto* nc = ON_NurbsCurve::Cast(src)) {
            auto c = std::make_shared<ON_NurbsCurve>(*nc);
            for (int i = 0; i < c->CVCount(); ++i) {
                ON_3dPoint q;
                nc->GetCV(i, q);
                c->SetCV(i, moved(q));
            }
            out.push_back(c);
        } else if (const auto* pt = ON_Point::Cast(src)) {
            out.push_back(std::make_shared<ON_Point>(moved(pt->point)));
        } else if (const auto* cloud = ON_PointCloud::Cast(src)) {
            auto c = std::make_shared<ON_PointCloud>(*cloud);
            for (int i = 0; i < c->m_P.Count(); ++i) c->m_P[i] = moved(cloud->m_P[i]);
            c->InvalidateBoundingBox();
            out.push_back(c);
        } else if (const auto* crv = ON_Curve::Cast(src)) {
            // Arcs, circles and the like: as NURBS, their control points moved.
            auto c = std::make_shared<ON_NurbsCurve>();
            if (crv->GetNurbForm(*c)) {
                for (int i = 0; i < c->CVCount(); ++i) {
                    ON_3dPoint q;
                    c->GetCV(i, q);
                    c->SetCV(i, moved(q));
                }
                out.push_back(c);
            }
        }
    }
    return out;
}

void Solver::show(std::vector<ON_Line>& lines, std::vector<ON_3dPoint>& points) const
{
    std::vector<ON_3dPoint> p;
    for (size_t gi = 0; gi < m_goals.size(); ++gi) {
        p.clear();
        for (int i : m_index[gi]) p.push_back(m_pos[i]);
        m_goals[gi]->show(p.data(), lines, points);
    }
}

std::map<std::uint64_t, Live>& lives()
{
    static std::map<std::uint64_t, Live> l;
    return l;
}
std::uint64_t liveKey(std::uint64_t node, int run) { return node * 64 + std::uint64_t(std::clamp(run, 0, 63)); }
Live& live(std::uint64_t key) { return lives()[key]; }
std::vector<Live*> livesOf(std::uint64_t node)
{
    std::vector<Live*> out;
    for (auto it = lives().lower_bound(liveKey(node, 0)); it != lives().end() && it->first <= liveKey(node, 63); ++it) out.push_back(&it->second);
    return out;
}
void forgetLives(std::uint64_t node)
{
    lives().erase(lives().lower_bound(liveKey(node, 0)), lives().upper_bound(liveKey(node, 63)));
}

}  // namespace dn::nodes::physics
