// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Reading a form in numbers (core/SculptProbe.h; docs/commands/sculpt_ai.md, card SCULPT-AI-C).
#include "core/SculptProbe.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

#include "core/Meshing.h"
#include "core/SubD.h"

namespace dn {

ON_Mesh probeMesh(const ON_Geometry& g, std::string& why)
{
    ON_Mesh m;
    if (const auto* mesh = ON_Mesh::Cast(&g)) m = *mesh;
    else if (const auto* sd = ON_SubD::Cast(&g)) m = subdSurfaceMesh(*sd);
    else if (const auto* b = ON_Brep::Cast(&g)) m = closedMesh(*b, meshQuality(g, 2));
    else if (const auto* s = ON_Surface::Cast(&g)) {
        ON_Brep b;
        ON_Surface* copy = s->DuplicateSurface();
        if (b.Create(copy)) m = closedMesh(b, meshQuality(b, 2));
        else delete copy;
    } else return why = "it is not a mesh, SubD, surface or polysurface", m;
    if (m.FaceCount() == 0) return why = "it has no faces to read", m;
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    return m;
}

// ---- curvature

struct CurvatureProbe::Impl {
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N;
    double edge = 0, cell = 1;
    ON_3dPoint origin = ON_3dPoint::Origin;
    std::unordered_map<long long, std::vector<int>> grid;
    long long key(int x, int y, int z) const { return (static_cast<long long>(x) * 73856093LL) ^ (static_cast<long long>(y) * 19349663LL) ^ (static_cast<long long>(z) * 83492791LL); }
    std::array<int, 3> cellOf(const ON_3dPoint& p) const
    {
        return {int(std::floor((p.x - origin.x) / cell)), int(std::floor((p.y - origin.y) / cell)), int(std::floor((p.z - origin.z) / cell))};
    }
    template <class F> void near(const ON_3dPoint& p, double r, F f) const
    {
        const int reach = int(std::ceil(r / cell));
        const auto c = cellOf(p);
        for (int x = c[0] - reach; x <= c[0] + reach; ++x)
            for (int y = c[1] - reach; y <= c[1] + reach; ++y)
                for (int z = c[2] - reach; z <= c[2] + reach; ++z) {
                    const auto it = grid.find(key(x, y, z));
                    if (it == grid.end()) continue;
                    for (int i : it->second)
                        if (P[size_t(i)].DistanceTo(p) <= r) f(i);
                }
    }
    int nearest(const ON_3dPoint& p) const
    {
        int best = -1;
        double bd = 1e300;
        for (double r = 2 * cell; best < 0 && r < 1e6 * cell; r *= 4)
            near(p, r, [&](int i) {
                const double dd = P[size_t(i)].DistanceTo(p);
                if (dd < bd) bd = dd, best = i;
            });
        if (best < 0)
            for (size_t i = 0; i < P.size(); ++i)
                if (const double dd = P[i].DistanceTo(p); dd < bd) bd = dd, best = int(i);
        return best;
    }
    ProbeCurvature fit(int i) const
    {
        ProbeCurvature c;
        c.at = P[size_t(i)];
        c.normal = N[size_t(i)];
        if (!c.normal.Unitize()) return c;
        ON_3dVector u, v;
        u.PerpendicularTo(c.normal);
        u.Unitize();
        v = ON_CrossProduct(c.normal, u);
        // Enough points: the reach grows until there are 12 (three rings of a regular mesh at most).
        std::vector<int> pts;
        double reach = 2.6 * edge;
        for (int round = 0; round < 3 && pts.size() < 12; ++round, reach *= 1.6) {
            pts.clear();
            near(c.at, reach, [&](int j) {
                if (N[size_t(j)] * c.normal > 0.2) pts.push_back(j);  // not the other side of a thin wall
            });
        }
        if (pts.size() < 6) return c;
        c.radius = reach / 1.6;
        // z = a x^2 + b x y + c y^2 + d x + e y (least squares; the place itself is the origin).
        double M[5][6] = {};
        for (int j : pts) {
            const ON_3dVector q = P[size_t(j)] - c.at;
            const double x = q * u, y = q * v, z = q * c.normal;
            const double row[5] = {x * x, x * y, y * y, x, y};
            for (int r = 0; r < 5; ++r) {
                for (int k = 0; k < 5; ++k) M[r][k] += row[r] * row[k];
                M[r][5] += row[r] * z;
            }
        }
        for (int col = 0; col < 5; ++col) {
            int piv = col;
            for (int r = col + 1; r < 5; ++r)
                if (std::abs(M[r][col]) > std::abs(M[piv][col])) piv = r;
            if (std::abs(M[piv][col]) < 1e-30) return c;
            for (int k = 0; k < 6; ++k) std::swap(M[col][k], M[piv][k]);
            for (int r = 0; r < 5; ++r) {
                if (r == col) continue;
                const double f = M[r][col] / M[col][col];
                for (int k = col; k < 6; ++k) M[r][k] -= f * M[col][k];
            }
        }
        const double a = M[0][5] / M[0][0], b = M[1][5] / M[1][1], cc = M[2][5] / M[2][2], dd = M[3][5] / M[3][3], ee = M[4][5] / M[4][4];
        // The second fundamental form over the first, at the origin of a graph z(x, y). A bulge falls away from the
        // normal (z negative): its sign is turned so that bulging out is positive.
        const double E = 1 + dd * dd, F = dd * ee, G = 1 + ee * ee, w = std::sqrt(1 + dd * dd + ee * ee);
        const double L = 2 * a / w, Mm = b / w, Nn = 2 * cc / w;
        const double den = E * G - F * F;
        const double gauss = (L * Nn - Mm * Mm) / den, mean = -(E * Nn - 2 * F * Mm + G * L) / (2 * den);
        const double root = std::sqrt(std::max(0.0, mean * mean - gauss));
        c.k1 = mean + root, c.k2 = mean - root, c.mean = mean, c.gauss = gauss;
        // Words: against the size of what was fitted (a curvature whose radius is over 50 times that is flat here).
        const double flat = 1.0 / (50 * std::max(c.radius, 1e-300));
        const bool f1 = std::abs(c.k1) < flat, f2 = std::abs(c.k2) < flat;
        c.shape = f1 && f2 ? "flat" : f2 ? "ridge" : f1 ? "valley" : c.k2 > 0 ? "convex" : c.k1 < 0 ? "concave" : "saddle";
        if (f2 && c.k1 < 0) c.shape = "valley";
        if (f1 && c.k2 > 0) c.shape = "ridge";
        c.ok = true;
        return c;
    }
};

CurvatureProbe::CurvatureProbe(const ON_Mesh& mesh) : d(new Impl)
{
    const int n = mesh.VertexCount();
    d->P.reserve(size_t(n)), d->N.reserve(size_t(n));
    ON_BoundingBox box;
    for (int i = 0; i < n; ++i) {
        d->P.push_back(mesh.Vertex(i));
        d->N.push_back(mesh.HasVertexNormals() ? ON_3dVector(mesh.m_N[i]) : ON_3dVector::ZeroVector);
        box.Set(d->P.back(), box.IsValid());
    }
    double sum = 0;
    long long count = 0;
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int c = F.IsQuad() ? 4 : 3;
        for (int k = 0; k < c; ++k) sum += d->P[size_t(F.vi[k])].DistanceTo(d->P[size_t(F.vi[(k + 1) % c])]), ++count;
    }
    d->edge = count ? sum / double(count) : 1;
    d->cell = std::max(2.6 * d->edge, 1e-9);
    d->origin = box.IsValid() ? box.m_min : ON_3dPoint::Origin;
    for (int i = 0; i < n; ++i) {
        const auto c = d->cellOf(d->P[size_t(i)]);
        d->grid[d->key(c[0], c[1], c[2])].push_back(i);
    }
}
CurvatureProbe::~CurvatureProbe() { delete d; }
double CurvatureProbe::edgeLength() const { return d->edge; }

ProbeCurvature CurvatureProbe::at(const ON_3dPoint& p) const
{
    const int i = d->nearest(p);
    if (i < 0) return {};
    ProbeCurvature c = d->fit(i);
    c.distance = d->P[size_t(i)].DistanceTo(p);
    return c;
}

ProbeRegion CurvatureProbe::region(const ON_3dPoint& centre, double radius) const
{
    ProbeRegion r;
    std::vector<int> pts;
    d->near(centre, radius, [&](int i) { pts.push_back(i); });
    if (pts.empty()) return r.why = "no point of the object within the radius", r;
    // At most 4000 fitted, evenly taken.
    const size_t step = std::max<size_t>(1, pts.size() / 4000);
    std::vector<double> means;
    double sharp = -1, level = 1e300;
    int convex = 0, concave = 0, saddle = 0, flat = 0;
    for (size_t k = 0; k < pts.size(); k += step) {
        const ProbeCurvature c = d->fit(pts[k]);
        if (!c.ok) continue;
        means.push_back(c.mean);
        const double big = std::max(std::abs(c.k1), std::abs(c.k2));
        if (big > sharp) sharp = big, r.sharpest = c;
        if (big < level) level = big, r.flattest = c;
        const std::string s = c.shape;
        (s == "convex" || s == "ridge" ? convex : s == "concave" || s == "valley" ? concave : s == "saddle" ? saddle : flat)++;
    }
    if (means.empty()) return r.why = "too few points there to fit a curvature", r;
    std::sort(means.begin(), means.end());
    r.points = int(means.size());
    r.meanMin = means.front(), r.meanMax = means.back(), r.meanMedian = means[means.size() / 2];
    const double n = double(means.size());
    r.convex = convex / n, r.concave = concave / n, r.saddle = saddle / n, r.flat = flat / n;
    r.ok = true;
    return r;
}

// ---- depth and normals along a direction

ProbeView probeView(const ON_Mesh& mesh, const ON_3dVector& direction, int resolution, const ON_3dPoint* centre, double radius)
{
    ProbeView v;
    ON_3dVector look = direction;
    if (!look.Unitize()) return v.why = "the direction has no length", v;
    v.toViewer = -look;
    // Up: the model's z, or its y when looking along z.
    ON_3dVector up = std::abs(look.z) > 0.999 ? ON_3dVector::YAxis : ON_3dVector::ZAxis;
    v.right = ON_CrossProduct(up, v.toViewer);
    v.right.Unitize();
    v.up = ON_CrossProduct(v.toViewer, v.right);
    const int n = mesh.VertexCount();
    if (!n || !mesh.FaceCount()) return v.why = "nothing to see", v;
    std::vector<std::array<double, 3>> q(static_cast<size_t>(n));
    double lo[3] = {1e300, 1e300, 1e300}, hi[3] = {-1e300, -1e300, -1e300};
    for (int i = 0; i < n; ++i) {
        const ON_3dVector p(mesh.Vertex(i));
        q[size_t(i)] = {p * v.right, p * v.up, p * v.toViewer};
        for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], q[size_t(i)][size_t(k)]), hi[k] = std::max(hi[k], q[size_t(i)][size_t(k)]);
    }
    double x0 = lo[0], x1 = hi[0], y0 = lo[1], y1 = hi[1];
    if (centre && radius > 0) {
        const ON_3dVector c(*centre);
        x0 = c * v.right - radius, x1 = c * v.right + radius, y0 = c * v.up - radius, y1 = c * v.up + radius;
    }
    const double w = x1 - x0, h = y1 - y0;
    if (!(w > 0) && !(h > 0)) return v.why = "nothing to see from there", v;
    resolution = std::clamp(resolution, 4, 256);
    v.cell = std::max(w, h) / resolution;
    v.columns = std::max(1, int(std::ceil(w / v.cell - 1e-9))), v.rows = std::max(1, int(std::ceil(h / v.cell - 1e-9)));
    const double near = hi[2];
    v.corner = ON_3dPoint(x0 * v.right + y1 * v.up + near * v.toViewer);
    v.depth.assign(size_t(v.columns) * v.rows, -1.0);
    v.normal.assign(size_t(v.columns) * v.rows, ON_3dVector::ZeroVector);
    auto tri = [&](int a, int b, int c) {
        const auto &A = q[size_t(a)], &B = q[size_t(b)], &C = q[size_t(c)];
        const double ax = (A[0] - x0) / v.cell, ay = (y1 - A[1]) / v.cell, bx = (B[0] - x0) / v.cell, by = (y1 - B[1]) / v.cell, cx = (C[0] - x0) / v.cell,
                     cy = (y1 - C[1]) / v.cell;
        const double det = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
        if (std::abs(det) < 1e-14) return;
        const int c0 = std::max(0, int(std::floor(std::min({ax, bx, cx})))), c1 = std::min(v.columns - 1, int(std::floor(std::max({ax, bx, cx}))));
        const int r0 = std::max(0, int(std::floor(std::min({ay, by, cy})))), r1 = std::min(v.rows - 1, int(std::floor(std::max({ay, by, cy}))));
        ON_3dVector nm = ON_CrossProduct(mesh.Vertex(b) - mesh.Vertex(a), mesh.Vertex(c) - mesh.Vertex(a));
        if (!nm.Unitize()) return;
        ON_3dVector seen(nm * v.right, nm * v.up, nm * v.toViewer);
        if (seen.z < 0) seen = -seen;  // the side that faces the viewer
        for (int r = r0; r <= r1; ++r)
            for (int col = c0; col <= c1; ++col) {
                const double px = col + 0.5, py = r + 0.5;
                const double w0 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / det, w1 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / det, w2 = 1 - w0 - w1;
                if (w0 < -1e-9 || w1 < -1e-9 || w2 < -1e-9) continue;
                const double depth = near - (w0 * A[2] + w1 * B[2] + w2 * C[2]);
                double& held = v.depth[size_t(r) * v.columns + col];
                if (held >= 0 && depth >= held) continue;
                held = std::max(0.0, depth);
                v.normal[size_t(r) * v.columns + col] = seen;
            }
    };
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    for (double dp : v.depth)
        if (dp >= 0) ++v.filled, v.depthMax = std::max(v.depthMax, dp);
    v.ok = true;
    return v;
}

}  // namespace dn
