// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 66E: the geometry the production checks and MakeReady share (core/ProductionMesh.h).
#include "core/ProductionMesh.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <thread>
#include <unordered_map>

#include "core/Export.h"

namespace dn::production {
namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// Ericson's closest point on a triangle.
ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double denom = 1.0 / (va + vb + vc);
    const double v = vb * denom, w = vc * denom;
    return a + ab * v + ac * w;
}

// Möller-Trumbore, both sides; the distance along the ray or NaN.
double rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    const double scale = e1.Length() * e2.Length();
    if (std::abs(det) <= 1e-14 * scale) return NAN;
    const double inv = 1.0 / det;
    const ON_3dVector s = o - a;
    const double u = inv * (s * h);
    if (u < 0 || u > 1) return NAN;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = inv * (d * q);
    if (v < 0 || u + v > 1) return NAN;
    return inv * (e2 * q);
}

}  // namespace

// ---------------------------------------------------------------- SolidMesh

SolidMesh::SolidMesh(const ON_Mesh& m)
{
    const int nv = m.VertexCount();
    if (nv < 3) return;
    std::vector<ON_3dPoint> raw(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) raw[size_t(i)] = m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
    ON_BoundingBox b;
    for (const auto& p : raw) b.Set(p, b.IsValid());
    // Points at one place made one (a mesh from separate faces still has a shared surface).
    const double q = std::max(b.Diagonal().Length(), 1e-12) * 1e-9;
    std::map<std::array<long long, 3>, int> at;
    std::vector<int> remap(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const std::array<long long, 3> key = {std::llround(raw[i].x / q), std::llround(raw[i].y / q), std::llround(raw[i].z / q)};
        auto it = at.find(key);
        if (it == at.end()) {
            it = at.emplace(key, int(m_pts.size())).first;
            m_pts.push_back(raw[i]);
        }
        remap[i] = it->second;
    }
    auto tri = [&](int a, int bb, int c) {
        if (a < 0 || bb < 0 || c < 0 || a >= nv || bb >= nv || c >= nv) return;
        const int x = remap[size_t(a)], y = remap[size_t(bb)], z = remap[size_t(c)];
        if (x == y || y == z || x == z) return;
        m_tris.push_back({x, y, z});
    };
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        tri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) tri(F.vi[0], F.vi[2], F.vi[3]);
    }
    build();
}

SolidMesh SolidMesh::of(const ON_Geometry& g, int quality)
{
    if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (!b) return {};
        SolidMesh s(exportMesh(*b, quality));
        s.faceOut();
        return s;
    }
    const ON_Mesh m = exportMesh(g, quality);
    if (m.FaceCount() == 0) return {};
    SolidMesh s(m);
    s.faceOut();
    return s;
}

std::vector<SolidMesh> SolidMesh::ofAll(const std::vector<const ON_Geometry*>& gs, int quality)
{
    std::vector<SolidMesh> out(gs.size());
    // Each geometry once (its lazily kept boxes are not to be filled from two threads at a time).
    std::vector<size_t> firstOf(gs.size());
    std::unordered_map<const ON_Geometry*, size_t> seen;
    std::vector<size_t> todo;
    for (size_t i = 0; i < gs.size(); ++i) {
        const auto [it, fresh] = seen.emplace(gs[i], i);
        firstOf[i] = it->second;
        if (fresh && gs[i]) todo.push_back(i);
    }
    const size_t threads = std::min<size_t>(todo.size(), std::clamp<size_t>(std::thread::hardware_concurrency(), 1, 8));
    std::atomic<size_t> next{0};
    auto work = [&]() {
        for (size_t k = next++; k < todo.size(); k = next++) out[todo[k]] = of(*gs[todo[k]], quality);
    };
    if (threads <= 1) {
        work();
    } else {
        std::vector<std::thread> pool;
        for (size_t t = 0; t < threads; ++t) pool.emplace_back(work);
        for (auto& th : pool) th.join();
    }
    for (size_t i = 0; i < gs.size(); ++i)
        if (firstOf[i] != i) out[i] = out[firstOf[i]];
    return out;
}

void SolidMesh::build()
{
    m_box = ON_BoundingBox();
    for (const auto& p : m_pts) m_box.Set(p, m_box.IsValid());
    m_cells.clear();
    if (m_tris.empty() || !m_box.IsValid()) return;
    const ON_3dVector size = m_box.Diagonal();
    const double diag = std::max(size.Length(), 1e-12);
    // Pad a little so nothing lies on the box's faces.
    m_box.m_min -= ON_3dVector(1, 1, 1) * diag * 1e-6;
    m_box.m_max += ON_3dVector(1, 1, 1) * diag * 1e-6;
    const ON_3dVector s = m_box.Diagonal();
    const double target = std::clamp(double(m_tris.size()) * 2.0, 64.0, 96.0 * 96.0 * 96.0);
    const double vol = std::max(s.x, diag * 1e-3) * std::max(s.y, diag * 1e-3) * std::max(s.z, diag * 1e-3);
    m_cell = std::cbrt(vol / target);
    for (int a = 0; a < 3; ++a) m_n[a] = std::clamp(int(std::ceil(s[a] / m_cell)), 1, 256);
    m_cells.assign(size_t(m_n[0]) * size_t(m_n[1]) * size_t(m_n[2]), {});
    for (size_t t = 0; t < m_tris.size(); ++t) {
        ON_BoundingBox tb;
        for (int c = 0; c < 3; ++c) tb.Set(m_pts[size_t(m_tris[t][size_t(c)])], tb.IsValid());
        int i0, j0, k0, i1, j1, k1;
        cellOf(tb.m_min, i0, j0, k0);
        cellOf(tb.m_max, i1, j1, k1);
        for (int k = k0; k <= k1; ++k)
            for (int j = j0; j <= j1; ++j)
                for (int i = i0; i <= i1; ++i) m_cells[size_t(cellIndex(i, j, k))].push_back(int(t));
    }
}

unsigned SolidMesh::nextStamp() const
{
    if (m_seen.size() != m_tris.size() || m_stamp == 0xffffffffu) m_seen.assign(m_tris.size(), 0), m_stamp = 0;
    return ++m_stamp;
}

void SolidMesh::cellOf(const ON_3dPoint& p, int& i, int& j, int& k) const
{
    auto idx = [&](int a) {
        const double sz = (m_box.m_max[a] - m_box.m_min[a]) / m_n[a];
        return std::clamp(int(std::floor((p[a] - m_box.m_min[a]) / std::max(sz, 1e-300))), 0, m_n[a] - 1);
    };
    i = idx(0), j = idx(1), k = idx(2);
}

ON_3dVector SolidMesh::normal(size_t t) const
{
    const auto& f = m_tris[t];
    ON_3dVector n = ON_CrossProduct(m_pts[size_t(f[1])] - m_pts[size_t(f[0])], m_pts[size_t(f[2])] - m_pts[size_t(f[0])]);
    n.Unitize();
    return n;
}

double SolidMesh::area(size_t t) const
{
    const auto& f = m_tris[t];
    return 0.5 * ON_CrossProduct(m_pts[size_t(f[1])] - m_pts[size_t(f[0])], m_pts[size_t(f[2])] - m_pts[size_t(f[0])]).Length();
}

ON_3dPoint SolidMesh::centre(size_t t) const
{
    const auto& f = m_tris[t];
    return (m_pts[size_t(f[0])] + m_pts[size_t(f[1])] + m_pts[size_t(f[2])]) / 3.0;
}

double SolidMesh::totalArea() const
{
    double a = 0;
    for (size_t t = 0; t < m_tris.size(); ++t) a += area(t);
    return a;
}

double SolidMesh::volume() const
{
    double v = 0;
    const ON_3dVector o = m_box.IsValid() ? ON_3dVector(m_box.Center()) : ON_3dVector::ZeroVector;
    for (const auto& f : m_tris) {
        const ON_3dVector a = ON_3dVector(m_pts[size_t(f[0])]) - o, b = ON_3dVector(m_pts[size_t(f[1])]) - o, c = ON_3dVector(m_pts[size_t(f[2])]) - o;
        v += a * ON_CrossProduct(b, c);
    }
    return v / 6.0;
}

void SolidMesh::faceOut()
{
    if (volume() < 0)
        for (auto& f : m_tris) std::swap(f[1], f[2]);
}

std::vector<SolidMesh::Crossing> SolidMesh::crossings(const ON_3dPoint& p, const ON_3dVector& dirIn, double maxT) const
{
    std::vector<Crossing> out;
    if (m_cells.empty()) return out;
    ON_3dVector d = dirIn;
    if (!d.Unitize()) return out;
    // The part of the line inside the box.
    double t0 = 0, t1 = maxT;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(d[a]) < 1e-15) {
            if (p[a] < m_box.m_min[a] || p[a] > m_box.m_max[a]) return out;
            continue;
        }
        double ta = (m_box.m_min[a] - p[a]) / d[a], tb = (m_box.m_max[a] - p[a]) / d[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
    }
    if (t0 > t1) return out;
    // Walk the cells it passes (Amanatides and Woo).
    const ON_3dPoint start = p + t0 * d;
    int c[3];
    cellOf(start, c[0], c[1], c[2]);
    int step[3];
    double tMax[3], tDelta[3];
    for (int a = 0; a < 3; ++a) {
        const double sz = (m_box.m_max[a] - m_box.m_min[a]) / m_n[a];
        if (d[a] > 1e-15) {
            step[a] = 1;
            tMax[a] = t0 + ((m_box.m_min[a] + (c[a] + 1) * sz) - start[a]) / d[a];
            tDelta[a] = sz / d[a];
        } else if (d[a] < -1e-15) {
            step[a] = -1;
            tMax[a] = t0 + ((m_box.m_min[a] + c[a] * sz) - start[a]) / d[a];
            tDelta[a] = -sz / d[a];
        } else {
            step[a] = 0;
            tMax[a] = kInf;
            tDelta[a] = kInf;
        }
    }
    const unsigned stamp = nextStamp();
    while (true) {
        for (int t : m_cells[size_t(cellIndex(c[0], c[1], c[2]))]) {
            if (m_seen[size_t(t)] == stamp) continue;
            m_seen[size_t(t)] = stamp;
            const auto& f = m_tris[size_t(t)];
            const double h = rayTriangle(p, d, m_pts[size_t(f[0])], m_pts[size_t(f[1])], m_pts[size_t(f[2])]);
            if (std::isnan(h) || h < 0 || h > maxT) continue;
            out.push_back({h, normal(size_t(t)) * d < 0, size_t(t)});
        }
        int a = 0;
        if (tMax[1] < tMax[a]) a = 1;
        if (tMax[2] < tMax[a]) a = 2;
        if (tMax[a] > t1) break;
        c[a] += step[a];
        if (c[a] < 0 || c[a] >= m_n[a]) break;
        tMax[a] += tDelta[a];
    }
    std::sort(out.begin(), out.end(), [](const Crossing& x, const Crossing& y) { return x.t < y.t; });
    // A line through an edge meets both faces there: once.
    const double eps = std::max(m_box.Diagonal().Length(), 1e-12) * 1e-9;
    std::vector<Crossing> merged;
    for (const auto& x : out)
        if (merged.empty() || x.t - merged.back().t > eps || x.entering != merged.back().entering) merged.push_back(x);
    return merged;
}

bool SolidMesh::inside(const ON_3dPoint& p) const
{
    if (m_cells.empty() || !m_box.IsPointIn(p)) return false;
    static const ON_3dVector dirs[3] = {ON_3dVector(1, 0.000731, 0.000419), ON_3dVector(0.000577, 1, -0.000313), ON_3dVector(-0.000461, 0.000223, 1)};
    int votes = 0;
    for (const auto& d : dirs) {
        const auto x = crossings(p, d);
        // Odd crossings, or the first crossing leaves.
        if (x.size() % 2 == 1) ++votes;
    }
    return votes >= 2;
}

double SolidMesh::distance(const ON_3dPoint& p, ON_3dPoint* nearest, size_t* triangle, double within) const
{
    if (m_cells.empty()) return kInf;
    int c[3];
    cellOf(p, c[0], c[1], c[2]);
    // How far p is outside the grid (the shells start there).
    double outside = 0;
    for (int a = 0; a < 3; ++a) outside = std::max({outside, m_box.m_min[a] - p[a], p[a] - m_box.m_max[a]});
    double cellMin = kInf;
    for (int a = 0; a < 3; ++a) cellMin = std::min(cellMin, (m_box.m_max[a] - m_box.m_min[a]) / m_n[a]);
    const unsigned stamp = nextStamp();
    double best = kInf;
    ON_3dPoint bestAt = ON_3dPoint::UnsetPoint;
    size_t bestTri = 0;
    const int most = std::max({m_n[0], m_n[1], m_n[2]});
    for (int r = 0; r <= most; ++r) {
        for (int k = c[2] - r; k <= c[2] + r; ++k) {
            if (k < 0 || k >= m_n[2]) continue;
            for (int j = c[1] - r; j <= c[1] + r; ++j) {
                if (j < 0 || j >= m_n[1]) continue;
                // Card 75C: the shell's own cells only (the whole cube was walked for each shell: points far from a
                // small part's grid took most of a filigree piece's minutes).
                const bool side = std::abs(k - c[2]) == r || std::abs(j - c[1]) == r;
                const int step = side || r == 0 ? 1 : 2 * r;
                for (int i = c[0] - r; i <= c[0] + r; i += step) {
                    if (i < 0 || i >= m_n[0]) continue;
                    for (int t : m_cells[size_t(cellIndex(i, j, k))]) {
                        if (m_seen[size_t(t)] == stamp) continue;
                        m_seen[size_t(t)] = stamp;
                        const auto& f = m_tris[size_t(t)];
                        const ON_3dPoint q = closestOnTriangle(p, m_pts[size_t(f[0])], m_pts[size_t(f[1])], m_pts[size_t(f[2])]);
                        const double dd = p.DistanceTo(q);
                        if (dd < best) best = dd, bestAt = q, bestTri = size_t(t);
                    }
                }
            }
        }
        if (best <= outside + r * cellMin) break;
        if (within <= outside + r * cellMin) {
            // Nothing nearer than `within` is left to find, and what was found is no nearer.
            best = kInf, bestAt = ON_3dPoint::UnsetPoint;
            break;
        }
    }
    if (nearest) *nearest = bestAt;
    if (triangle) *triangle = bestTri;
    return best;
}

bool SolidMesh::within(const ON_3dPoint& p, double tol) const
{
    if (m_cells.empty()) return false;
    ON_BoundingBox b(p - ON_3dVector(tol, tol, tol), p + ON_3dVector(tol, tol, tol));
    ON_BoundingBox meet;
    if (!meet.Intersection(b, m_box)) return false;
    int i0, j0, k0, i1, j1, k1;
    cellOf(b.m_min, i0, j0, k0);
    cellOf(b.m_max, i1, j1, k1);
    const unsigned stamp = nextStamp();
    for (int k = k0; k <= k1; ++k)
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                for (int t : m_cells[size_t(cellIndex(i, j, k))]) {
                    if (m_seen[size_t(t)] == stamp) continue;
                    m_seen[size_t(t)] = stamp;
                    const auto& f = m_tris[size_t(t)];
                    if (p.DistanceTo(closestOnTriangle(p, m_pts[size_t(f[0])], m_pts[size_t(f[1])], m_pts[size_t(f[2])])) <= tol) return true;
                }
    return false;
}

void SolidMesh::transform(const ON_Xform& xf)
{
    for (auto& p : m_pts) p.Transform(xf);
    if (xf.Determinant() < 0)
        for (auto& f : m_tris) std::swap(f[1], f[2]);
    build();
}

ON_Mesh SolidMesh::toMesh() const
{
    ON_Mesh m(int(m_tris.size()), int(m_pts.size()), false, false);
    for (const auto& p : m_pts) m.m_V.Append(ON_3fPoint(p));
    for (const auto& f : m_tris) {
        ON_MeshFace F;
        F.vi[0] = f[0], F.vi[1] = f[1], F.vi[2] = f[2], F.vi[3] = f[2];
        m.m_F.Append(F);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

// ---------------------------------------------------------------- together

double unionVolume(const std::vector<const SolidMesh*>& solids, double spacing)
{
    ON_BoundingBox all;
    for (const SolidMesh* s : solids)
        if (s && !s->empty()) all.Union(s->box());
    if (!all.IsValid()) return 0;
    const ON_3dVector size = all.Diagonal();
    const double h = spacing > 0 ? spacing : std::max(size.y, size.z) / 160.0;
    if (h <= 0) return 0;
    const int ny = std::max(1, int(std::ceil(size.y / h))), nz = std::max(1, int(std::ceil(size.z / h)));
    const double hy = size.y / ny, hz = size.z / nz;
    double total = 0;
    std::vector<std::pair<double, double>> spans;
    for (int j = 0; j < ny; ++j)
        for (int k = 0; k < nz; ++k) {
            const double y = all.m_min.y + (j + 0.5) * hy, z = all.m_min.z + (k + 0.5) * hz;
            spans.clear();
            for (const SolidMesh* s : solids) {
                if (!s || s->empty() || y < s->box().m_min.y || y > s->box().m_max.y || z < s->box().m_min.z || z > s->box().m_max.z) continue;
                const ON_3dPoint from(s->box().m_min.x - 1e-6 * (1 + std::abs(s->box().m_min.x)), y + 1.3e-9 * hy, z - 0.7e-9 * hz);
                const auto x = s->crossings(from, ON_3dVector::XAxis);
                for (size_t i = 0; i + 1 < x.size(); i += 2) spans.push_back({from.x + x[i].t, from.x + x[i + 1].t});
            }
            if (spans.empty()) continue;
            std::sort(spans.begin(), spans.end());
            double a = spans[0].first, b = spans[0].second;
            for (size_t i = 1; i < spans.size(); ++i) {
                if (spans[i].first > b) {
                    total += b - a;
                    a = spans[i].first, b = spans[i].second;
                } else {
                    b = std::max(b, spans[i].second);
                }
            }
            total += b - a;
        }
    return total * hy * hz;
}

bool touching(const SolidMesh& a, const SolidMesh& b, double tol)
{
    if (a.empty() || b.empty()) return false;
    ON_BoundingBox ba = a.box(), bb = b.box();
    ba.m_min -= ON_3dVector(tol, tol, tol), ba.m_max += ON_3dVector(tol, tol, tol);
    ON_BoundingBox meet;
    if (!meet.Intersection(ba, bb)) return false;
    auto test = [&](const SolidMesh& x, const SolidMesh& y) {
        ON_BoundingBox yb = y.box();
        yb.m_min -= ON_3dVector(tol, tol, tol), yb.m_max += ON_3dVector(tol, tol, tol);
        const auto& pts = x.points();
        std::vector<size_t> in;
        for (size_t i = 0; i < pts.size(); ++i)
            if (yb.IsPointIn(pts[i])) in.push_back(i);
        const size_t stride = std::max<size_t>(1, in.size() / 600);
        for (size_t n = 0; n < in.size(); n += stride)
            if (y.within(pts[in[n]], tol)) return true;
        // One inside the other without their surfaces meeting: a few points looked at are enough.
        const size_t few = std::max<size_t>(1, in.size() / 24);
        for (size_t n = 0; n < in.size(); n += few)
            if (y.inside(pts[in[n]])) return true;
        return false;
    };
    return test(a, b) || test(b, a);
}

std::vector<std::vector<int>> touchingGroups(const std::vector<const SolidMesh*>& solids, double tol)
{
    std::vector<int> parent(solids.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
    for (size_t i = 0; i < solids.size(); ++i)
        for (size_t j = i + 1; j < solids.size(); ++j) {
            if (!solids[i] || !solids[j] || root(int(i)) == root(int(j))) continue;
            if (touching(*solids[i], *solids[j], tol)) parent[size_t(root(int(i)))] = root(int(j));
        }
    std::map<int, std::vector<int>> groups;
    for (size_t i = 0; i < solids.size(); ++i)
        if (solids[i] && !solids[i]->empty()) groups[root(int(i))].push_back(int(i));
    std::vector<std::vector<int>> out;
    for (auto& [r, g] : groups) out.push_back(std::move(g));
    std::sort(out.begin(), out.end(), [](const auto& x, const auto& y) { return x.size() > y.size(); });
    return out;
}

// ---------------------------------------------------------------- walls

std::vector<WallRay> wallRays(const SolidMesh& mesh, size_t target)
{
    std::vector<WallRay> rays;
    if (mesh.empty()) return rays;
    target = std::max<size_t>(target, 16);
    const size_t nt = mesh.triangles().size();
    const size_t stride = nt > target ? (nt + target - 1) / target : 1;
    const double spacing = std::sqrt(std::max(mesh.totalArea(), 1e-18) / double(target)) * 1.4;
    const auto& P = mesh.points();
    for (size_t t = 0; t < nt; t += stride) {
        const auto& f = mesh.triangles()[t];
        const ON_3dPoint a = P[size_t(f[0])], b = P[size_t(f[1])], c = P[size_t(f[2])];
        const double edge = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        const int k = stride > 1 ? 1 : std::clamp(int(std::ceil(edge / spacing)), 1, 8);
        const ON_3dVector n = mesh.normal(t);
        const double area = mesh.area(t) * double(std::min(stride, nt - t)) / double(k * k);
        // The k x k small triangles' middles (a barycentric grid).
        for (int i = 0; i < k; ++i)
            for (int j = 0; j < k - i; ++j)
                for (int up = 0; up < (i + j < k - 1 ? 2 : 1); ++up) {
                    const double u = (i + (up ? 2.0 : 1.0) / 3.0) / k, v = (j + (up ? 2.0 : 1.0) / 3.0) / k;
                    WallRay r;
                    r.p = a + u * (b - a) + v * (c - a);
                    r.n = n, r.area = area;
                    rays.push_back(r);
                }
    }
    const double skip = 1e-6 * std::max(mesh.box().Diagonal().Length(), 1e-9);
    for (WallRay& r : rays)
        for (const auto& x : mesh.crossings(r.p - r.n * skip, -r.n)) {
            if (x.entering) continue;
            // Across a wall, not along it: the far side faces the ray squarely enough.
            if (std::abs(mesh.normal(x.triangle) * r.n) >= 0.26) r.t = x.t + skip;
            break;
        }
    return rays;
}

WallStats wallStats(const std::vector<WallRay>& rays, double thinBelow, double ignoreBelow)
{
    WallStats w;
    double total = 0, thin = 0;
    for (const WallRay& r : rays) {
        total += r.area;
        if (!std::isfinite(r.t) || r.t < ignoreBelow) continue;
        if (!w.measured || r.t < w.thinnest) w.thinnest = r.t, w.at = r.p;
        w.thickest = std::max(w.thickest, r.t);
        w.measured = true;
        if (r.t < thinBelow) thin += r.area;
    }
    w.thinShare = total > 0 ? thin / total : 0;
    return w;
}

// ---------------------------------------------------------------- overhangs and supports

Overhang overhangs(const SolidMesh& m, const ON_3dVector& upIn, double limitDeg, double bedTol, double bed)
{
    Overhang o;
    ON_3dVector up = upIn;
    if (!up.Unitize() || m.empty()) return o;
    const double limit = std::sin(limitDeg * ON_PI / 180.0);
    double low = kInf;
    for (const auto& p : m.points()) low = std::min(low, ON_3dVector(p) * up);
    if (std::isfinite(bed)) low = bed;
    const auto& tris = m.triangles();
    std::vector<char> over(tris.size(), 0);
    for (size_t t = 0; t < tris.size(); ++t) {
        const double nu = m.normal(t) * up;
        if (nu >= -limit) continue;
        bool onBed = true;
        for (int c = 0; c < 3; ++c) onBed = onBed && ON_3dVector(m.points()[size_t(tris[t][size_t(c)])]) * up <= low + bedTol;
        if (onBed) continue;
        over[t] = 1;
        o.triangles.push_back(t);
        o.area += m.area(t);
        o.worstDeg = std::max(o.worstDeg, std::asin(std::min(1.0, -nu)) * 180.0 / ON_PI);
    }
    // Regions: over-faces sharing a corner.
    std::vector<int> parent(tris.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
    std::unordered_map<int, int> firstAt;
    for (size_t t : o.triangles)
        for (int c = 0; c < 3; ++c) {
            const int v = tris[t][size_t(c)];
            auto it = firstAt.find(v);
            if (it == firstAt.end()) firstAt[v] = int(t);
            else parent[size_t(root(int(t)))] = root(it->second);
        }
    std::map<int, std::pair<double, ON_3dVector>> regions;  // area, area-weighted centre
    for (size_t t : o.triangles) {
        auto& r = regions[root(int(t))];
        r.first += m.area(t);
        r.second += ON_3dVector(m.centre(t)) * m.area(t);
    }
    o.regions = int(regions.size());
    for (const auto& [k, r] : regions)
        if (r.first > o.worstRegionArea) {
            o.worstRegionArea = r.first;
            o.worst = ON_3dPoint(r.second / std::max(r.first, 1e-300));
        }
    return o;
}

std::vector<Support> supportsUnder(const std::vector<const SolidMesh*>& solids, double limitDeg, double spacing, double bedZ, double minHeight)
{
    std::vector<Support> out;
    ON_BoundingBox all;
    for (const SolidMesh* s : solids)
        if (s && !s->empty()) all.Union(s->box());
    if (!all.IsValid() || spacing <= 0) return out;
    const double limit = std::sin(limitDeg * ON_PI / 180.0);
    const int nx = std::max(1, int(std::floor((all.m_max.x - all.m_min.x) / spacing))), ny = std::max(1, int(std::floor((all.m_max.y - all.m_min.y) / spacing)));
    const double ox = 0.5 * ((all.m_max.x - all.m_min.x) - (nx - 1) * spacing), oy = 0.5 * ((all.m_max.y - all.m_min.y) - (ny - 1) * spacing);
    struct Hit {
        double z;
        bool entering;
        double nz;
    };
    std::vector<Hit> hits;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const double x = all.m_min.x + ox + i * spacing, y = all.m_min.y + oy + j * spacing;
            hits.clear();
            const double z0 = std::min(bedZ, all.m_min.z) - 1;
            for (const SolidMesh* s : solids) {
                if (!s || s->empty() || x < s->box().m_min.x || x > s->box().m_max.x || y < s->box().m_min.y || y > s->box().m_max.y) continue;
                for (const auto& c : s->crossings(ON_3dPoint(x, y, z0), ON_3dVector::ZAxis)) hits.push_back({z0 + c.t, c.entering, s->normal(c.triangle).z});
            }
            std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.z < b.z; });
            int depth = 0;
            double below = bedZ;
            bool belowIsPart = false;
            for (const Hit& h : hits) {
                if (h.entering) {
                    if (depth == 0 && h.nz < -limit && h.z - below >= minHeight) out.push_back({ON_3dPoint(x, y, h.z), ON_3dPoint(x, y, below), belowIsPart});
                    ++depth;
                } else {
                    depth = std::max(0, depth - 1);
                    if (depth == 0) below = h.z, belowIsPart = true;
                }
            }
        }
    return out;
}

// ---------------------------------------------------------------- simple meshes

ON_Mesh tubeMesh(const ON_3dPoint& a, const ON_3dPoint& b, double ra, double rb, int sides)
{
    ON_Mesh m;
    ON_3dVector ax = b - a;
    if (!ax.Unitize() || sides < 3) return m;
    ON_3dVector u;
    u.PerpendicularTo(ax);
    u.Unitize();
    const ON_3dVector v = ON_CrossProduct(ax, u);
    for (int ring = 0; ring < 2; ++ring) {
        const ON_3dPoint c = ring ? b : a;
        const double r = std::max(ring ? rb : ra, 0.0);
        for (int i = 0; i < sides; ++i) {
            const double t = 2 * ON_PI * i / sides;
            m.m_V.Append(ON_3fPoint(c + r * (std::cos(t) * u + std::sin(t) * v)));
        }
    }
    const int ca = m.m_V.Count();
    m.m_V.Append(ON_3fPoint(a));
    m.m_V.Append(ON_3fPoint(b));
    auto face = [&](int p, int q, int r, int s) {
        ON_MeshFace F;
        F.vi[0] = p, F.vi[1] = q, F.vi[2] = r, F.vi[3] = s;
        m.m_F.Append(F);
    };
    for (int i = 0; i < sides; ++i) {
        const int n = (i + 1) % sides;
        face(i, n, sides + n, sides + i);       // side, out
        face(ca, n, i, i);                       // the cap at a, facing back along the axis
        face(ca + 1, sides + i, sides + n, sides + n);  // the cap at b
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

ON_Mesh boxMesh(const ON_BoundingBox& b)
{
    ON_Mesh m;
    ON_3dPoint c[8];
    b.GetCorners(c);
    for (const auto& p : c) m.m_V.Append(ON_3fPoint(p));
    // GetCorners numbers them 4x + 2y + z; each face below is a loop of four, wound outward by its own normal.
    const int quads[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
    const ON_3dPoint mid = b.Center();
    for (const auto& q : quads) {
        ON_MeshFace F;
        F.vi[0] = q[0], F.vi[1] = q[1], F.vi[2] = q[2], F.vi[3] = q[3];
        const ON_3dVector n = ON_CrossProduct(c[q[1]] - c[q[0]], c[q[2]] - c[q[0]]);
        const ON_3dPoint fc = (c[q[0]] + c[q[1]] + c[q[2]] + c[q[3]]) / 4.0;
        if (n * (fc - mid) < 0) std::swap(F.vi[1], F.vi[3]);
        m.m_F.Append(F);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

ON_Mesh appendMeshes(const std::vector<const ON_Mesh*>& meshes)
{
    ON_Mesh out;
    std::vector<const ON_Mesh*> v;
    for (const ON_Mesh* m : meshes)
        if (m && m->FaceCount() > 0) v.push_back(m);
    if (v.empty()) return out;
    out.Append(int(v.size()), v.data());
    if (!out.HasFaceNormals()) out.ComputeFaceNormals();
    out.ComputeVertexNormals();
    return out;
}

double polygonArea(const std::vector<ON_2dPoint>& poly)
{
    double a = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % poly.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

bool insidePolygon(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

}  // namespace dn::production
