// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Voxel fields (docs/commands/remesh_retopo.md, remesh_ngons.md, voxel.md). See VoxelField.h.
#include "core/VoxelField.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

inline double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// Squared distances along one row (Felzenszwalb and Huttenlocher's lower envelope of parabolas), `f` in place.
void edt1(float* f, size_t n, size_t stride, std::vector<float>& d, std::vector<int>& v, std::vector<float>& z)
{
    const float inf = std::numeric_limits<float>::max();
    d.resize(n);
    v.resize(n);
    z.resize(n + 1);
    int k = 0;
    v[0] = 0;
    z[0] = -inf;
    z[1] = inf;
    auto F = [&](size_t q) { return f[q * stride]; };
    for (size_t q = 1; q < n; ++q) {
        if (F(q) >= inf) continue;
        if (F(size_t(v[size_t(k)])) >= inf) {
            v[size_t(k)] = int(q);
            continue;
        }
        float s;
        for (;;) {
            const size_t p = size_t(v[size_t(k)]);
            s = ((F(q) + float(q * q)) - (F(p) + float(p * p))) / (2.0f * float(q) - 2.0f * float(p));
            if (s <= z[size_t(k)] && k > 0) {
                --k;
                continue;
            }
            break;
        }
        ++k;
        v[size_t(k)] = int(q);
        z[size_t(k)] = s;
        z[size_t(k) + 1] = inf;
    }
    if (F(size_t(v[0])) >= inf) return;  // nothing in this row
    k = 0;
    for (size_t q = 0; q < n; ++q) {
        while (z[size_t(k) + 1] < float(q)) ++k;
        const float dq = float(q) - float(v[size_t(k)]);
        d[q] = dq * dq + F(size_t(v[size_t(k)]));
    }
    for (size_t q = 0; q < n; ++q) f[q * stride] = d[q];
}

int threadCount(int asked)
{
    if (asked > 0) return asked;
    const unsigned hw = std::thread::hardware_concurrency();
    return int(std::clamp(hw, 1u, 16u));
}

// Runs body(begin, end) over [0, n) in `threads` pieces of about `chunk` items handed out in turn; `go` (called on the
// calling thread between pieces with the fraction done) stops it when false. False when stopped.
bool parallelFor(size_t n, int threads, size_t chunk, const std::function<void(size_t, size_t)>& body,
                 const std::function<bool(double)>& go)
{
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> stop{false};
    auto work = [&] {
        for (;;) {
            if (stop) return;
            const size_t b = next.fetch_add(chunk);
            if (b >= n) return;
            const size_t e = std::min(n, b + chunk);
            body(b, e);
            done += e - b;
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(work);
    // The calling thread works too, and reports between its pieces.
    for (;;) {
        if (go && !go(double(done) / double(std::max<size_t>(n, 1)))) stop = true;
        if (stop) break;
        const size_t b = next.fetch_add(chunk);
        if (b >= n) break;
        const size_t e = std::min(n, b + chunk);
        body(b, e);
        done += e - b;
    }
    for (auto& t : pool) t.join();
    return !stop;
}

}  // namespace

// ---------------------------------------------------------------- ScalarGrid

ScalarGrid ScalarGrid::over(const ON_BoundingBox& box, double h, double pad)
{
    ScalarGrid g;
    g.h = h;
    g.origin = box.m_min - V3(pad, pad, pad);
    g.nx = size_t(std::ceil((box.m_max.x - box.m_min.x + 2 * pad) / h)) + 1;
    g.ny = size_t(std::ceil((box.m_max.y - box.m_min.y + 2 * pad) / h)) + 1;
    g.nz = size_t(std::ceil((box.m_max.z - box.m_min.z + 2 * pad) / h)) + 1;
    g.v.assign(g.count(), 0.0f);
    return g;
}

double ScalarGrid::sample(const ON_3dPoint& p) const
{
    if (v.empty()) return 0;
    auto split = [&](double c, double o, size_t n, size_t& i, double& t) {
        double x = (c - o) / h;
        x = std::clamp(x, 0.0, double(n - 1));
        i = std::min(size_t(x), n >= 2 ? n - 2 : 0);
        t = n >= 2 ? x - double(i) : 0;
    };
    size_t i, j, k;
    double tx, ty, tz;
    split(p.x, origin.x, nx, i, tx);
    split(p.y, origin.y, ny, j, ty);
    split(p.z, origin.z, nz, k, tz);
    const size_t i1 = std::min(i + 1, nx - 1), j1 = std::min(j + 1, ny - 1), k1 = std::min(k + 1, nz - 1);
    auto V = [&](size_t a, size_t b, size_t c) { return double(v[at(a, b, c)]); };
    const double c00 = V(i, j, k) * (1 - tx) + V(i1, j, k) * tx, c10 = V(i, j1, k) * (1 - tx) + V(i1, j1, k) * tx;
    const double c01 = V(i, j, k1) * (1 - tx) + V(i1, j, k1) * tx, c11 = V(i, j1, k1) * (1 - tx) + V(i1, j1, k1) * tx;
    const double c0 = c00 * (1 - ty) + c10 * ty, c1 = c01 * (1 - ty) + c11 * ty;
    return c0 * (1 - tz) + c1 * tz;
}

ON_3dVector ScalarGrid::gradient(const ON_3dPoint& p) const
{
    const double e = 0.5 * h;
    return V3(sample(p + V3(e, 0, 0)) - sample(p - V3(e, 0, 0)), sample(p + V3(0, e, 0)) - sample(p - V3(0, e, 0)),
              sample(p + V3(0, 0, e)) - sample(p - V3(0, 0, e))) /
           (2 * e);
}

double gridStepFor(const ON_BoundingBox& box, int cells)
{
    if (!box.IsValid()) return 0;
    const V3 d = box.Diagonal();
    const double longest = std::max({d.x, d.y, d.z});
    return longest > 0 ? longest / std::max(1, cells) : 0;
}

void squaredDistanceTransform(std::vector<float>& f, size_t nx, size_t ny, size_t nz)
{
    std::vector<float> d, z;
    std::vector<int> v;
    for (size_t k = 0; k < nz; ++k)
        for (size_t j = 0; j < ny; ++j) edt1(&f[(k * ny + j) * nx], nx, 1, d, v, z);
    for (size_t k = 0; k < nz; ++k)
        for (size_t i = 0; i < nx; ++i) edt1(&f[k * ny * nx + i], ny, nx, d, v, z);
    for (size_t j = 0; j < ny; ++j)
        for (size_t i = 0; i < nx; ++i) edt1(&f[j * nx + i], nz, nx * ny, d, v, z);
}

// ---------------------------------------------------------------- TriangleTree

std::vector<Triangle3> trianglesOfMeshes(const std::vector<const ON_Mesh*>& meshes)
{
    std::vector<Triangle3> tris;
    for (const ON_Mesh* m : meshes) {
        if (!m) continue;
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            if (F.vi[0] < 0 || F.vi[0] >= m->m_V.Count()) continue;
            tris.push_back({m->Vertex(F.vi[0]), m->Vertex(F.vi[1]), m->Vertex(F.vi[2])});
            if (F.IsQuad()) tris.push_back({m->Vertex(F.vi[0]), m->Vertex(F.vi[2]), m->Vertex(F.vi[3])});
        }
    }
    return tris;
}

TriangleTree::TriangleTree(std::vector<Triangle3> tris) : m_tris(std::move(tris))
{
    m_order.resize(m_tris.size());
    for (size_t i = 0; i < m_order.size(); ++i) m_order[i] = int(i);
    if (!m_tris.empty()) {
        m_nodes.reserve(2 * m_tris.size() / 3 + 2);
        build(0, int(m_tris.size()));
    }
}

ON_BoundingBox TriangleTree::box() const { return m_nodes.empty() ? ON_BoundingBox() : m_nodes[0].box; }

ON_3dVector TriangleTree::normal(int t) const
{
    const auto& T = m_tris[size_t(t)];
    V3 n = cross(T[1] - T[0], T[2] - T[0]);
    n.Unitize();
    return n;
}

int TriangleTree::build(int first, int count)
{
    const int id = int(m_nodes.size());
    m_nodes.emplace_back();
    Node node;
    node.first = first;
    node.count = count;
    V3 an(0, 0, 0), ac(0, 0, 0);
    double area = 0;
    ON_BoundingBox cbox;
    for (int i = first; i < first + count; ++i) {
        const auto& T = m_tris[size_t(m_order[size_t(i)])];
        for (const P3& p : T) node.box.Set(p, node.box.IsValid());
        const V3 c = 0.5 * cross(T[1] - T[0], T[2] - T[0]);
        const double a = c.Length();
        an += c;
        const P3 mid = (T[0] + T[1] + T[2]) / 3;
        ac += a * V3(mid);
        area += a;
        cbox.Set(mid, cbox.IsValid());
    }
    node.areaNormal = an;
    node.centre = area > 0 ? P3(ac / area) : node.box.Center();
    for (int c = 0; c < 8; ++c) node.radius = std::max(node.radius, node.centre.DistanceTo(node.box.Corner(c & 1, (c >> 1) & 1, (c >> 2) & 1)));
    if (count > 4) {
        const V3 d = cbox.Diagonal();
        const int axis = d.x >= d.y && d.x >= d.z ? 0 : d.y >= d.z ? 1 : 2;
        const int mid = first + count / 2;
        std::nth_element(m_order.begin() + first, m_order.begin() + mid, m_order.begin() + first + count, [&](int a, int b) {
            const auto& A = m_tris[size_t(a)];
            const auto& B = m_tris[size_t(b)];
            return A[0][axis] + A[1][axis] + A[2][axis] < B[0][axis] + B[1][axis] + B[2][axis];
        });
        node.left = build(first, mid - first);
        node.right = build(mid, first + count - mid);
    }
    m_nodes[size_t(id)] = node;
    return id;
}

TriangleTree::Nearest TriangleTree::nearest(const ON_3dPoint& p, double maxDistance) const
{
    Nearest best;
    best.distance = maxDistance;
    if (m_nodes.empty()) return best;
    auto boxDist2 = [&](const ON_BoundingBox& b) {
        double d = 0;
        for (int k = 0; k < 3; ++k) {
            const double v = p[k] < b.m_min[k] ? b.m_min[k] - p[k] : p[k] > b.m_max[k] ? p[k] - b.m_max[k] : 0;
            d += v * v;
        }
        return d;
    };
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        if (boxDist2(n.box) >= best.distance * best.distance) continue;
        if (n.left < 0) {
            for (int i = n.first; i < n.first + n.count; ++i) {
                const int t = m_order[size_t(i)];
                const auto& T = m_tris[size_t(t)];
                const P3 q = closestOnTriangle(p, T[0], T[1], T[2]);
                const double d = q.DistanceTo(p);
                if (d < best.distance) best = {q, d, t};
            }
            continue;
        }
        const double dl = boxDist2(m_nodes[size_t(n.left)].box), dr = boxDist2(m_nodes[size_t(n.right)].box);
        if (sp + 2 > 128) continue;
        if (dl < dr) stack[sp++] = n.right, stack[sp++] = n.left;
        else stack[sp++] = n.left, stack[sp++] = n.right;
    }
    return best;
}

bool TriangleTree::ray(const ON_3dPoint& from, const ON_3dVector& dir, double& tHit, int* triangle, bool bothWays) const
{
    if (m_nodes.empty()) return false;
    const double inf = 1e300;
    double best = inf;
    int bestT = -1;
    auto slab = [&](const ON_BoundingBox& b, double& t0, double& t1) {
        t0 = bothWays ? -inf : 0;
        t1 = inf;
        for (int k = 0; k < 3; ++k) {
            const double eps = 1e-12 * (std::abs(b.m_max[k]) + std::abs(b.m_min[k]) + 1);
            if (std::abs(dir[k]) < 1e-300) {
                if (from[k] < b.m_min[k] - eps || from[k] > b.m_max[k] + eps) return false;
                continue;
            }
            double a = (b.m_min[k] - eps - from[k]) / dir[k], c = (b.m_max[k] + eps - from[k]) / dir[k];
            if (a > c) std::swap(a, c);
            t0 = std::max(t0, a);
            t1 = std::min(t1, c);
            if (t0 > t1) return false;
        }
        return true;
    };
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        double t0, t1;
        if (!slab(n.box, t0, t1)) continue;
        if (!bothWays && t0 > std::abs(best)) continue;
        if (n.left < 0) {
            for (int i = n.first; i < n.first + n.count; ++i) {
                const int t = m_order[size_t(i)];
                const auto& T = m_tris[size_t(t)];
                const V3 e1 = T[1] - T[0], e2 = T[2] - T[0];
                const V3 pv = cross(dir, e2);
                const double det = dot(e1, pv);
                if (std::abs(det) < 1e-300) continue;
                const double inv = 1 / det;
                const V3 tv = from - T[0];
                const double u = dot(tv, pv) * inv;
                if (u < -1e-9 || u > 1 + 1e-9) continue;
                const V3 qv = cross(tv, e1);
                const double v = dot(dir, qv) * inv;
                if (v < -1e-9 || u + v > 1 + 1e-9) continue;
                const double tt = dot(e2, qv) * inv;
                if (!bothWays && tt < 0) continue;
                if (std::abs(tt) < std::abs(best)) best = tt, bestT = t;
            }
            continue;
        }
        if (sp + 2 <= 128) stack[sp++] = n.left, stack[sp++] = n.right;
    }
    if (bestT < 0) return false;
    tHit = best;
    if (triangle) *triangle = bestT;
    return true;
}

bool TriangleTree::firstAlongLine(const ON_3dPoint& from, const ON_3dVector& dir, double& tHit, int* triangle) const
{
    if (m_nodes.empty()) return false;
    // Start well before the tree's box along the line, then the first hit going forward.
    const double back = from.DistanceTo(box().Center()) + box().Diagonal().Length();
    const double len = dir.Length();
    if (!(len > 0)) return false;
    const ON_3dPoint start = from - (back / len) * dir;
    double t = 0;
    if (!ray(start, dir, t, triangle, false)) return false;
    tHit = t - back / len;
    return true;
}

double TriangleTree::winding(const ON_3dPoint& p, double beta) const
{
    if (m_nodes.empty()) return 0;
    double sum = 0;
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        const V3 r = n.centre - p;
        const double d = r.Length();
        if (d > beta * n.radius && n.left >= 0) {
            sum += dot(r, n.areaNormal) / (d * d * d);  // a far cluster as one dipole (times 4 pi)
            continue;
        }
        if (n.left < 0) {
            for (int i = n.first; i < n.first + n.count; ++i) {
                const auto& T = m_tris[size_t(m_order[size_t(i)])];
                const V3 a = T[0] - p, b = T[1] - p, c = T[2] - p;
                const double la = a.Length(), lb = b.Length(), lc = c.Length();
                const double num = dot(a, cross(b, c));
                const double den = la * lb * lc + dot(a, b) * lc + dot(a, c) * lb + dot(b, c) * la;
                sum += 2 * std::atan2(num, den);  // the solid angle the triangle covers seen from p
            }
            continue;
        }
        if (sp + 2 <= 128) stack[sp++] = n.left, stack[sp++] = n.right;
    }
    return sum / (4 * ON_PI);
}

// ---------------------------------------------------------------- solids

std::vector<char> solidInside(const TriangleTree& tree, const ScalarGrid& g, int threads,
                              const std::function<bool(double)>& progress)
{
    std::vector<char> in(g.count(), 0);
    const bool ok = parallelFor(
        g.count(), threadCount(threads), 4096,
        [&](size_t b, size_t e) {
            for (size_t id = b; id < e; ++id) in[id] = std::abs(tree.winding(g.node(id))) > 0.5 ? 1 : 0;
        },
        progress);
    if (!ok) return {};
    return in;
}

ScalarGrid solidSignedDistance(const TriangleTree& tree, const SolidFieldSettings& s,
                               const std::function<bool(double)>& progress)
{
    auto go = [&](double f) { return !progress || progress(f); };
    if (tree.empty()) return {};
    const ON_BoundingBox box = tree.box();
    double h = s.h > 0 ? s.h : gridStepFor(box, s.cells);
    if (!(h > 0)) h = std::max(box.Diagonal().Length(), 1.0) / std::max(1, s.cells);
    const double pad = s.pad > 0 ? s.pad : 3 * h;
    ScalarGrid g = ScalarGrid::over(box, h, pad);
    const size_t N = g.count();
    const float inf = std::numeric_limits<float>::max();
    const int threads = threadCount(s.threads);

    // Exact distances within two steps of the triangles, each thread on its own slabs of z.
    std::vector<float> exact(N, inf);
    const double reach = 2 * h;
    const auto& tris = tree.triangles();
    auto cellOf = [&](double v, double o) { return long(std::floor((v - o) / h)); };
    auto clampIdx = [](long v, size_t n) { return size_t(std::clamp(v, 0L, long(n) - 1)); };
    // Triangles sorted into z slabs so each slab looks at its own.
    const size_t slab = 4;
    const size_t nslabs = (g.nz + slab - 1) / slab;
    std::vector<std::vector<int>> bySlab(nslabs);
    for (size_t t = 0; t < tris.size(); ++t) {
        double lo = tris[t][0].z, hi = lo;
        for (const P3& p : tris[t]) lo = std::min(lo, p.z), hi = std::max(hi, p.z);
        const size_t k0 = clampIdx(cellOf(lo - reach, g.origin.z), g.nz), k1 = clampIdx(cellOf(hi + reach, g.origin.z) + 1, g.nz);
        for (size_t sl = k0 / slab; sl <= k1 / slab && sl < nslabs; ++sl) bySlab[sl].push_back(int(t));
    }
    if (!go(0.02)) return {};
    const bool ok = parallelFor(
        nslabs, threads, 1,
        [&](size_t b, size_t e) {
            for (size_t sl = b; sl < e; ++sl) {
                const size_t kLo = sl * slab, kHi = std::min(g.nz, kLo + slab);
                for (int t : bySlab[sl]) {
                    const auto& T = tris[size_t(t)];
                    ON_BoundingBox bb;
                    for (const P3& p : T) bb.Set(p, bb.IsValid());
                    const size_t i0 = clampIdx(cellOf(bb.m_min.x - reach, g.origin.x), g.nx), i1 = clampIdx(cellOf(bb.m_max.x + reach, g.origin.x) + 1, g.nx);
                    const size_t j0 = clampIdx(cellOf(bb.m_min.y - reach, g.origin.y), g.ny), j1 = clampIdx(cellOf(bb.m_max.y + reach, g.origin.y) + 1, g.ny);
                    const size_t k0 = std::max(kLo, clampIdx(cellOf(bb.m_min.z - reach, g.origin.z), g.nz));
                    const size_t k1 = std::min(kHi - 1, clampIdx(cellOf(bb.m_max.z + reach, g.origin.z) + 1, g.nz));
                    for (size_t k = k0; k <= k1 && k < kHi; ++k)
                        for (size_t j = j0; j <= j1; ++j)
                            for (size_t i = i0; i <= i1; ++i) {
                                const P3 p = g.node(i, j, k);
                                const float d = float(p.DistanceTo(closestOnTriangle(p, T[0], T[1], T[2])));
                                float& c = exact[g.at(i, j, k)];
                                if (d < c) c = d;
                            }
                }
            }
        },
        [&](double f) { return go(0.02 + 0.2 * f); });
    if (!ok) return {};
    // Further out: the distance transform from the nodes within a step and a half.
    std::vector<float> f(N, inf);
    for (size_t id = 0; id < N; ++id)
        if (exact[id] <= 1.5 * h) f[id] = 0;
    squaredDistanceTransform(f, g.nx, g.ny, g.nz);
    for (size_t id = 0; id < N; ++id)
        g.v[id] = exact[id] < inf ? exact[id] : (f[id] < inf ? float(std::sqrt(double(f[id])) * h + 1.5 * h) : float(1e30));
    exact.clear();
    exact.shrink_to_fit();
    f.clear();
    f.shrink_to_fit();
    if (!go(0.3)) return {};
    // Inside or outside by the winding number.
    const bool ok2 = parallelFor(
        N, threads, 2048,
        [&](size_t b, size_t e) {
            for (size_t id = b; id < e; ++id)
            {
                // A node right on the surface keeps a sign (0 would read as outside, leaving a speck).
                g.v[id] = std::max(g.v[id], float(1e-6 * h));
                if (std::abs(tree.winding(g.node(id))) > 0.5) g.v[id] = -g.v[id];
            }
        },
        [&](double x) { return go(0.3 + 0.7 * x); });
    if (!ok2) return {};
    for (float& x : g.v) x = -x;  // positive inside
    go(1);
    return g;
}

// ---------------------------------------------------------------- iso-surface, smoothing

ON_Mesh isoSurface(const ScalarGrid& g, double level, const std::function<bool(double)>& progress)
{
    auto go = [&](double f) { return !progress || progress(f); };
    ON_Mesh out;
    if (g.nx < 2 || g.ny < 2 || g.nz < 2) return out;
    auto val = [&](size_t id) {
        double v = double(g.v[id]) - level;
        if (v == 0) v = -1e-9;
        return v;
    };
    static const int perms[6][3] = {{1, 2, 4}, {1, 4, 2}, {2, 1, 4}, {2, 4, 1}, {4, 1, 2}, {4, 2, 1}};
    std::unordered_map<std::uint64_t, int> edgeVertex;
    auto vertexOn = [&](size_t a, size_t b) {
        const std::uint64_t k = a < b ? (std::uint64_t(a) << 32) ^ b : (std::uint64_t(b) << 32) ^ a;
        auto it = edgeVertex.find(k);
        if (it != edgeVertex.end()) return it->second;
        const double fa = val(a), fb = val(b);
        const double t = fa / (fa - fb);
        const P3 pa = g.node(a), pb = g.node(b);
        const int vi = out.m_V.Count();
        out.SetVertex(vi, pa + t * (pb - pa));
        edgeVertex.emplace(k, vi);
        return vi;
    };
    auto tri = [&](int a, int b, int c, const P3& inside) {
        const P3 pa = out.Vertex(a), pb = out.Vertex(b), pc = out.Vertex(c);
        const V3 n = ON_CrossProduct(pb - pa, pc - pa);
        if (n * (pa - inside) < 0) std::swap(b, c);
        out.SetTriangle(out.m_F.Count(), a, b, c);
    };
    for (size_t k = 0; k + 1 < g.nz; ++k) {
        if ((k & 7) == 0 && !go(double(k) / double(g.nz))) return ON_Mesh();
        for (size_t j = 0; j + 1 < g.ny; ++j)
            for (size_t i = 0; i + 1 < g.nx; ++i) {
                size_t c[8];
                bool pos = false, neg = false;
                for (int b = 0; b < 8; ++b) {
                    c[b] = g.at(i + (b & 1), j + ((b >> 1) & 1), k + ((b >> 2) & 1));
                    (val(c[b]) > 0 ? pos : neg) = true;
                }
                if (!pos || !neg) continue;
                for (const auto& p : perms) {
                    const size_t t[4] = {c[0], c[p[0]], c[p[0] | p[1]], c[7]};
                    size_t in[4], ot[4];
                    int ni = 0, no = 0;
                    for (size_t v : t) {
                        if (val(v) > 0) in[ni++] = v;
                        else ot[no++] = v;
                    }
                    if (ni == 0 || no == 0) continue;
                    if (ni == 1 || no == 1) {
                        const size_t lone = ni == 1 ? in[0] : ot[0];
                        const size_t* others = ni == 1 ? ot : in;
                        const int a = vertexOn(lone, others[0]), b = vertexOn(lone, others[1]), d = vertexOn(lone, others[2]);
                        tri(a, b, d, ni == 1 ? g.node(lone) : g.node(in[0]));
                    } else {
                        const int a = vertexOn(in[0], ot[0]), b = vertexOn(in[0], ot[1]);
                        const int d = vertexOn(in[1], ot[1]), e = vertexOn(in[1], ot[0]);
                        const P3 mid = 0.5 * (g.node(in[0]) + g.node(in[1]));
                        tri(a, b, d, mid);
                        tri(a, d, e, mid);
                    }
                }
            }
    }
    go(1);
    return out;
}

void taubinSmooth(ON_Mesh& m, int passes)
{
    const int nv = m.m_V.Count();
    if (passes <= 0 || nv == 0) return;
    std::vector<std::vector<int>> nb(static_cast<size_t>(nv));
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        for (int i = 0; i < k; ++i) {
            nb[size_t(F.vi[i])].push_back(F.vi[(i + 1) % k]);
            nb[size_t(F.vi[(i + 1) % k])].push_back(F.vi[i]);
        }
    }
    for (auto& v : nb) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    std::vector<P3> p(static_cast<size_t>(nv)), q(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) p[size_t(i)] = m.Vertex(i);
    for (int pass = 0; pass < passes; ++pass)
        for (double w : {0.5, -0.53}) {
            for (int i = 0; i < nv; ++i) {
                const auto& n = nb[size_t(i)];
                if (n.empty()) {
                    q[size_t(i)] = p[size_t(i)];
                    continue;
                }
                V3 c(0, 0, 0);
                for (int j : n) c += V3(p[size_t(j)]);
                c /= double(n.size());
                q[size_t(i)] = p[size_t(i)] + w * (P3(c) - p[size_t(i)]);
            }
            p.swap(q);
        }
    for (int i = 0; i < nv; ++i) m.SetVertex(i, p[size_t(i)]);
}

}  // namespace dn
