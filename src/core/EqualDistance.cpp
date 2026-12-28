// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// EqualDistance's model (EqualDistance.h, docs/commands/equal_distance.md).
#include "core/EqualDistance.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <queue>
#include <unordered_map>

#include "core/DiffGrowth.h"
#include "core/IsoRemesh.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"

namespace dn {

namespace {

using nodes::measure::RayTree;
using nodes::measure::TriMesh;

constexpr double kInf = std::numeric_limits<double>::infinity();

ON_3dVector cross(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { return ON_CrossProduct(b - a, c - a); }

double areaOf(const TriMesh& m)
{
    double a = 0;
    for (const auto& t : m.t) a += cross(m.v[size_t(t[0])], m.v[size_t(t[1])], m.v[size_t(t[2])]).Length() / 2;
    return a;
}

// Points used by no triangle taken out.
void compact(TriMesh& m)
{
    std::vector<int> map(m.v.size(), -1);
    std::vector<ON_3dPoint> v;
    for (auto& t : m.t)
        for (int& k : t) {
            int& to = map[size_t(k)];
            if (to < 0) to = int(v.size()), v.push_back(m.v[size_t(k)]);
            k = to;
        }
    m.v = std::move(v);
}

std::shared_ptr<const ON_Brep> brepOf(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g) return nullptr;
    if (const ON_Brep* b = ON_Brep::Cast(g.get())) return {g, b};
    if (const ON_Extrusion* e = ON_Extrusion::Cast(g.get())) return std::shared_ptr<const ON_Brep>(e->BrepForm());
    if (ON_SubD::Cast(g.get())) return nullptr;
    if (const ON_Surface* s = ON_Surface::Cast(g.get())) return std::shared_ptr<const ON_Brep>(s->BrepForm());
    return nullptr;
}

// ---------------------------------------------------------------- distance

// The distance at C from A and B known (a straight front from a virtual source beyond AB); infinite when the way from it
// does not cross AB.
double front(const ON_3dPoint& A, const ON_3dPoint& B, const ON_3dPoint& C, double ta, double tb)
{
    const ON_3dVector ab = B - A;
    const double c = ab.Length();
    if (c < 1e-300) return kInf;
    const ON_3dVector e1 = ab / c, ac = C - A;
    const double cx = ac * e1, cy = (ac - cx * e1).Length();
    if (cy < 1e-300) return kInf;
    const double sx = (ta * ta - tb * tb + c * c) / (2 * c), sy2 = ta * ta - sx * sx;
    if (sy2 < 0) return kInf;
    const double sy = -std::sqrt(sy2), xi = sx + (cx - sx) * (-sy) / (cy - sy);
    if (xi < -1e-12 * c || xi > c * (1 + 1e-12)) return kInf;
    return std::hypot(cx - sx, cy - sy);
}

struct Around {  // the triangles at each point
    std::vector<int> first, tri;
    explicit Around(const TriMesh& m) : first(m.v.size() + 1, 0), tri(m.t.size() * 3)
    {
        for (const auto& t : m.t)
            for (int k : t) ++first[size_t(k) + 1];
        std::partial_sum(first.begin(), first.end(), first.begin());
        std::vector<int> at(first.begin(), first.end() - 1);
        for (size_t t = 0; t < m.t.size(); ++t)
            for (int k : m.t[t]) tri[size_t(at[size_t(k)]++)] = int(t);
    }
};

using Seeds = std::vector<std::pair<int, double>>;

// Fast marching from the seeds. `limit` (with `slack`): a point farther than its limit plus the slack is not gone past.
// `reached`: the points settled, in order.
void march(const TriMesh& m, const Around& around, const Seeds& seeds, const std::vector<double>* limit, double slack,
           std::vector<double>& T, std::vector<int>& reached)
{
    using Item = std::pair<double, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
    reached.clear();
    std::vector<unsigned char>& done = *[] {
        static thread_local std::vector<unsigned char> d;
        return &d;
    }();
    done.assign(m.v.size(), 0);
    for (const auto& [v, t] : seeds)
        if (t < T[size_t(v)]) T[size_t(v)] = t, heap.push({t, v});
    while (!heap.empty()) {
        const auto [t, v] = heap.top();
        heap.pop();
        if (done[size_t(v)] || t > T[size_t(v)]) continue;
        done[size_t(v)] = 1;
        reached.push_back(v);
        if (limit && t > (*limit)[size_t(v)] + slack) continue;
        for (int i = around.first[size_t(v)]; i < around.first[size_t(v) + 1]; ++i) {
            const auto& F = m.t[size_t(around.tri[size_t(i)])];
            for (int k = 0; k < 3; ++k) {
                const int c = F[size_t(k)];
                if (c == v || done[size_t(c)]) continue;
                const int b = F[0] != v && F[0] != c ? F[0] : F[1] != v && F[1] != c ? F[1] : F[2];
                double cand = T[size_t(v)] + m.v[size_t(v)].DistanceTo(m.v[size_t(c)]);
                if (done[size_t(b)]) {
                    const double u = front(m.v[size_t(v)], m.v[size_t(b)], m.v[size_t(c)], T[size_t(v)], T[size_t(b)]);
                    if (u >= std::max(T[size_t(v)], T[size_t(b)])) cand = std::min(cand, u);
                }
                if (cand < T[size_t(c)]) T[size_t(c)] = cand, heap.push({cand, c});
            }
        }
    }
}

std::uint64_t pairKey(int a, int b) { return (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b)); }

// Every side of the triangles: its number for each triangle's sides (k: from corner k to k + 1), and how often it is used.
struct Sides {
    std::vector<std::array<int, 3>> of;
    std::vector<int> uses;
    explicit Sides(const TriMesh& m) : of(m.t.size())
    {
        struct E {
            std::uint64_t key;
            int t, k;
        };
        std::vector<E> e;
        e.reserve(m.t.size() * 3);
        for (size_t t = 0; t < m.t.size(); ++t)
            for (int k = 0; k < 3; ++k) e.push_back({pairKey(m.t[t][size_t(k)], m.t[t][size_t((k + 1) % 3)]), int(t), k});
        std::sort(e.begin(), e.end(), [](const E& a, const E& b) { return a.key < b.key; });
        for (size_t i = 0; i < e.size(); ++i) {
            if (i == 0 || e[i].key != e[i - 1].key) uses.push_back(0);
            ++uses.back();
            of[size_t(e[i].t)][size_t(e[i].k)] = int(uses.size()) - 1;
        }
    }
};

// Which way to offset each point: its normal, longer at a sharp edge so both sides move by the same distance.
std::vector<ON_3dVector> offsetsOf(const TriMesh& m, const Around& around)
{
    std::vector<ON_3dVector> fn(m.t.size()), n(m.v.size(), ON_3dVector::ZeroVector);
    for (size_t t = 0; t < m.t.size(); ++t) {
        fn[t] = cross(m.v[size_t(m.t[t][0])], m.v[size_t(m.t[t][1])], m.v[size_t(m.t[t][2])]);
        for (int k : m.t[t]) n[size_t(k)] += fn[t];
        fn[t].Unitize();
    }
    for (size_t v = 0; v < m.v.size(); ++v) {
        if (!n[v].Unitize()) continue;
        double least = 1;
        for (int i = around.first[v]; i < around.first[v + 1]; ++i) least = std::min(least, n[v] * fn[size_t(around.tri[size_t(i)])]);
        n[v] = n[v] / std::max(0.5, least);
    }
    return n;
}

// Conjugate gradients on the triangles' cotangent Laplacian times `k`, plus `mass` on the diagonal.
struct Laplacian {
    std::vector<int> first, to;
    std::vector<double> w, diag;
    Laplacian(const TriMesh& m, const std::vector<std::array<double, 3>>& cot) : first(m.v.size() + 1, 0), diag(m.v.size(), 0)
    {
        std::vector<std::pair<std::uint64_t, double>> e;
        e.reserve(m.t.size() * 6);
        for (size_t t = 0; t < m.t.size(); ++t)
            for (int k = 0; k < 3; ++k) {
                const int a = m.t[t][size_t((k + 1) % 3)], b = m.t[t][size_t((k + 2) % 3)];
                const double c = cot[t][size_t(k)] / 2;
                e.push_back({std::uint64_t(std::uint32_t(a)) << 32 | std::uint32_t(b), c});
                e.push_back({std::uint64_t(std::uint32_t(b)) << 32 | std::uint32_t(a), c});
            }
        std::sort(e.begin(), e.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (size_t i = 0; i < e.size();) {
            double s = 0;
            size_t j = i;
            for (; j < e.size() && e[j].first == e[i].first; ++j) s += e[j].second;
            const int a = int(e[i].first >> 32);
            to.push_back(int(e[i].first & 0xffffffffu)), w.push_back(s);
            ++first[size_t(a) + 1];
            diag[size_t(a)] += s;
            i = j;
        }
        std::partial_sum(first.begin(), first.end(), first.begin());
    }
    void solve(double k, const std::vector<double>& mass, const std::vector<double>& b, std::vector<double>& x, int most) const
    {
        const size_t n = diag.size();
        std::vector<double> r(n), p(n), q(n), z(n), inv(n);
        auto mul = [&](const std::vector<double>& a, std::vector<double>& out) {
            nodes::measure::parallelFor((n + 4095) / 4096, 0, nullptr, [&](size_t block) {
                for (size_t i = block * 4096; i < std::min(n, (block + 1) * 4096); ++i) {
                    double s = (mass[i] + k * diag[i]) * a[i];
                    for (int j = first[i]; j < first[i + 1]; ++j) s -= k * w[size_t(j)] * a[size_t(to[size_t(j)])];
                    out[i] = s;
                }
            });
        };
        mul(x, r);
        double rz = 0, r0 = 0;
        for (size_t i = 0; i < n; ++i) {
            inv[i] = 1 / std::max(mass[i] + k * diag[i], 1e-300);
            r[i] = b[i] - r[i], z[i] = inv[i] * r[i], p[i] = z[i];
            rz += r[i] * z[i], r0 += b[i] * inv[i] * b[i];
        }
        for (int it = 0; it < most && rz > 1e-14 * r0 && rz > 0; ++it) {
            mul(p, q);
            double pq = 0;
            for (size_t i = 0; i < n; ++i) pq += p[i] * q[i];
            if (!(pq > 0)) break;
            const double a = rz / pq;
            double next = 0;
            for (size_t i = 0; i < n; ++i) {
                x[i] += a * p[i], r[i] -= a * q[i], z[i] = inv[i] * r[i];
                next += r[i] * z[i];
            }
            const double beta = next / rz;
            rz = next;
            for (size_t i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
        }
    }
};

// The folds rounded: the distance blurred over about `reach`, then made again from its directions so that it still grows by
// one for each unit along the surface (the heat method's second half).
void smoothDistance(const TriMesh& m, double reach, const Seeds& seeds, std::vector<double>& T)
{
    const size_t n = m.v.size();
    std::vector<std::array<double, 3>> cot(m.t.size());
    std::vector<double> mass(n, 0), d = T;
    for (double& x : d)
        if (!std::isfinite(x)) x = 0;
    for (size_t t = 0; t < m.t.size(); ++t) {
        const double A2 = cross(m.v[size_t(m.t[t][0])], m.v[size_t(m.t[t][1])], m.v[size_t(m.t[t][2])]).Length();
        for (int k = 0; k < 3; ++k) {
            const ON_3dPoint& o = m.v[size_t(m.t[t][size_t(k)])];
            cot[t][size_t(k)] = std::clamp((m.v[size_t(m.t[t][size_t((k + 1) % 3)])] - o) * (m.v[size_t(m.t[t][size_t((k + 2) % 3)])] - o) /
                                               std::max(A2, 1e-300), -20.0, 20.0);
            mass[size_t(m.t[t][size_t(k)])] += A2 / 6;
        }
    }
    const Laplacian L(m, cot);
    std::vector<double> b(n), u = d;
    for (size_t i = 0; i < n; ++i) b[i] = mass[i] * d[i];
    L.solve(reach * reach, mass, b, u, 600);
    std::fill(b.begin(), b.end(), 0.0);
    for (size_t t = 0; t < m.t.size(); ++t) {
        const auto& F = m.t[t];
        ON_3dVector N = cross(m.v[size_t(F[0])], m.v[size_t(F[1])], m.v[size_t(F[2])]);
        if (!N.Unitize()) continue;
        ON_3dVector g = ON_3dVector::ZeroVector;
        for (int k = 0; k < 3; ++k) g += u[size_t(F[size_t(k)])] * ON_CrossProduct(N, m.v[size_t(F[size_t((k + 2) % 3)])] - m.v[size_t(F[size_t((k + 1) % 3)])]);
        // Where fronts met the blurred distance is nearly level: its slope fades out there (a full one would make every
        // small unevenness of that ridge a hill of its own, and push the distances up).
        const double slope = g.Length() / std::max(cross(m.v[size_t(F[0])], m.v[size_t(F[1])], m.v[size_t(F[2])]).Length(), 1e-300);
        if (!g.Unitize()) continue;
        const double part = std::min(1.0, slope / 0.45);
        g *= part * part * (3 - 2 * part);
        for (int k = 0; k < 3; ++k) {
            const size_t i = size_t(F[size_t((k + 1) % 3)]), j = size_t(F[size_t((k + 2) % 3)]);
            const double v = cot[t][size_t(k)] / 2 * (g * (m.v[i] - m.v[j]));
            b[i] += v, b[j] -= v;
        }
    }
    double total = 0;
    for (double a : mass) total += a;
    // A trace of mass holds each separate piece where the plain distance has it.
    const double hold = 1e-7 / std::max(total, 1e-300);
    std::vector<double> tiny(n);
    for (size_t i = 0; i < n; ++i) tiny[i] = hold * mass[i], b[i] += tiny[i] * d[i];
    L.solve(1, tiny, b, d, 2500);
    double at = 0, w = 0;
    for (const auto& [v, t] : seeds) at += d[size_t(v)] - t, w += 1;
    at = w > 0 ? at / w : 0;
    for (size_t i = 0; i < n; ++i)
        if (std::isfinite(T[i])) T[i] = std::max(0.0, d[i] - at);
}

// ---------------------------------------------------------------- cutting at levels

struct Cut {
    TriMesh mesh;
    std::vector<ON_3dVector> normal;
    std::vector<int> level;   // the level each point lies on, or -1
    std::vector<int> band;    // per triangle: how many levels lie below it (-1: no start reaches it)
};

// The field's values moved off the levels by a hair, so no point lies exactly on one.
std::vector<double> offLevels(const EqualDistanceField& f, const std::vector<double>& levels)
{
    std::vector<double> d = f.distance;
    const double hair = 1e-9 * std::max(f.farthest, 1e-300);
    for (double& x : d) {
        const auto it = std::lower_bound(levels.begin(), levels.end(), x - hair);
        if (it != levels.end() && std::abs(*it - x) < hair) x = *it + 2 * hair;
    }
    return d;
}

// The place of `level` on the side from a to b, whichever way round it is asked.
double along(double da, double db, double level) { return (level - da) / (db - da); }

// The field with each point that lies very near a level moved onto it (along the surface, the way the distance grows), so
// cutting there leaves no slivers. Points where fronts meet stay: the distance has no one direction there.
EqualDistanceField ontoLevels(const EqualDistanceField& f, const std::vector<double>& levels)
{
    EqualDistanceField g = f;
    const size_t nv = f.mesh.v.size();
    const Around around(f.mesh);
    const Sides sides(f.mesh);
    std::vector<char> rim(nv, 0);
    for (size_t t = 0; t < f.mesh.t.size(); ++t)
        for (int k = 0; k < 3; ++k)
            if (sides.uses[size_t(sides.of[t][size_t(k)])] == 1) rim[size_t(f.mesh.t[t][size_t(k)])] = rim[size_t(f.mesh.t[t][size_t((k + 1) % 3)])] = 1;
    std::vector<ON_3dVector> way(nv, ON_3dVector::ZeroVector);
    std::vector<double> size(nv, kInf), weight(nv, 0);
    for (const auto& F : f.mesh.t) {
        const ON_3dPoint* p[3] = {&f.mesh.v[size_t(F[0])], &f.mesh.v[size_t(F[1])], &f.mesh.v[size_t(F[2])]};
        ON_3dVector N = cross(*p[0], *p[1], *p[2]);
        const double A = N.Length();
        double least = kInf;
        for (int k = 0; k < 3; ++k) least = std::min(least, A / std::max(p[k]->DistanceTo(*p[(k + 1) % 3]), 1e-300));  // its heights
        ON_3dVector d = ON_3dVector::ZeroVector;
        if (A > 0) {
            N = N / A;
            for (int k = 0; k < 3; ++k) d += f.distance[size_t(F[size_t(k)])] * ON_CrossProduct(N, *p[(k + 2) % 3] - *p[(k + 1) % 3]);
        }
        for (int k : F) way[size_t(k)] += d, weight[size_t(k)] += A, size[size_t(k)] = std::min(size[size_t(k)], least);
    }
    for (size_t v = 0; v < nv; ++v) {
        const double d = f.distance[v];
        if (d < 0 || !(weight[v] > 0)) continue;
        const auto it = std::lower_bound(levels.begin(), levels.end(), d);
        double to = kInf;
        if (it != levels.end()) to = *it;
        if (it != levels.begin() && d - *(it - 1) < std::abs(to - d)) to = *(it - 1);
        if (!(std::abs(to - d) < 0.2 * size[v])) continue;
        const ON_3dVector g0 = way[v] / weight[v];
        // Where bands meet in a point (a pass between two starts) a point on the level would pinch them together.
        int turns = 0;
        for (int i = around.first[v]; i < around.first[v + 1]; ++i) {
            const auto& F = f.mesh.t[size_t(around.tri[size_t(i)])];
            const int k = F[0] == int(v) ? 0 : F[1] == int(v) ? 1 : 2;
            turns += (f.distance[size_t(F[size_t((k + 1) % 3)])] < to) != (f.distance[size_t(F[size_t((k + 2) % 3)])] < to);
        }
        if (g0.Length() < 0.97 || turns > (rim[v] ? 1 : 2)) {
            if (std::abs(to - d) < 1e-9 * f.farthest) g.distance[v] = to + 2e-9 * f.farthest;
            continue;
        }
        g.mesh.v[v] = f.mesh.v[v] + ((to - d) / g0.Length()) * (g0 / g0.Length());
        g.distance[v] = to;
    }
    return g;
}

int findRoot(std::vector<int>& p, int i)
{
    while (p[size_t(i)] != i) i = p[size_t(i)] = p[size_t(p[size_t(i)])];
    return i;
}

// Corners of a triangle in one place made one point, and the triangles that leaves without area taken out. A flat triangle
// (three points on a line, where fronts meet) is cut on two of its sides at the same place; one such pair makes the whole
// strip an invalid mesh.
void weldCorners(Cut& c, double hair)
{
    std::vector<int> to;
    for (const auto& t : c.mesh.t)
        for (int k = 0; k < 3; ++k) {
            int a = t[size_t(k)], b = t[size_t((k + 1) % 3)];
            const double gap = c.mesh.v[size_t(a)].DistanceTo(c.mesh.v[size_t(b)]);
            const bool sameLevel = c.level[size_t(a)] >= 0 && c.level[size_t(a)] == c.level[size_t(b)];
            if (gap > 0 && !(sameLevel && gap < hair)) continue;
            if (to.empty()) to.resize(c.mesh.v.size()), std::iota(to.begin(), to.end(), 0);
            a = findRoot(to, a), b = findRoot(to, b);
            if (c.level[size_t(a)] < 0) std::swap(a, b);  // the one on a level stays
            to[size_t(b)] = a;
        }
    if (to.empty()) return;
    size_t n = 0;
    for (size_t i = 0; i < c.mesh.t.size(); ++i) {
        auto t = c.mesh.t[i];
        for (int& v : t) v = findRoot(to, v);
        if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0]) continue;
        c.mesh.t[n] = t, c.band[n] = c.band[i], ++n;
    }
    c.mesh.t.resize(n), c.band.resize(n);
}

Cut cutAt(const EqualDistanceField& field, const std::vector<double>& levels)
{
    const EqualDistanceField f = ontoLevels(field, levels);
    const std::vector<double>& d = f.distance;
    Cut c;
    c.mesh.v = f.mesh.v;
    c.normal = f.normal;
    c.level.assign(f.mesh.v.size(), -1);
    for (size_t v = 0; v < d.size(); ++v)
        if (const auto it = std::lower_bound(levels.begin(), levels.end(), d[v]); it != levels.end() && *it == d[v]) c.level[v] = int(it - levels.begin());
    const Sides sides(f.mesh);
    std::unordered_map<std::uint64_t, int> made;
    made.reserve(f.mesh.t.size());
    auto at = [&](int side, int a, int b, int level) {
        const auto [it, fresh] = made.emplace(std::uint64_t(std::uint32_t(side)) << 32 | std::uint32_t(level), int(c.mesh.v.size()));
        if (fresh) {
            if (a > b) std::swap(a, b);
            const double t = along(d[size_t(a)], d[size_t(b)], levels[size_t(level)]);
            c.mesh.v.push_back(f.mesh.v[size_t(a)] + t * (f.mesh.v[size_t(b)] - f.mesh.v[size_t(a)]));
            c.normal.push_back((1 - t) * f.normal[size_t(a)] + t * f.normal[size_t(b)]);
            c.level.push_back(level);
        }
        return it->second;
    };
    auto add = [&](int x, int y, int z, int band, bool flip) {
        if (x == y || y == z || z == x) return;
        if (flip) std::swap(y, z);
        c.mesh.t.push_back({x, y, z});
        c.band.push_back(band);
    };
    for (size_t t = 0; t < f.mesh.t.size(); ++t) {
        const auto& F = f.mesh.t[t];
        if (d[size_t(F[0])] < 0 || d[size_t(F[1])] < 0 || d[size_t(F[2])] < 0) {
            add(F[0], F[1], F[2], -1, false);
            continue;
        }
        std::array<int, 3> o = {0, 1, 2};
        std::sort(o.begin(), o.end(), [&](int a, int b) { return d[size_t(F[size_t(a)])] < d[size_t(F[size_t(b)])]; });
        const bool flip = (o[1] + 3 - o[0]) % 3 != 1;
        const int A = F[size_t(o[0])], B = F[size_t(o[1])], C = F[size_t(o[2])];
        auto sideOf = [&](int i, int j) { return sides.of[t][size_t((i + 1) % 3 == j ? i : j)]; };
        const int AC = sideOf(o[0], o[2]), AB = sideOf(o[0], o[1]), BC = sideOf(o[1], o[2]);
        // Levels strictly between A and C cut it; `left` runs along AC, `right` along A B C.
        int l = int(std::upper_bound(levels.begin(), levels.end(), d[size_t(A)]) - levels.begin());
        int left = A, right = A;
        bool passed = false;  // B is behind
        if (d[size_t(A)] == d[size_t(B)]) right = B, passed = true;
        for (;; ++l) {
            const bool last = l >= int(levels.size()) || levels[size_t(l)] >= d[size_t(C)];
            const double at0 = last ? d[size_t(C)] : levels[size_t(l)];
            const int nl = last ? C : at(AC, A, C, l);
            const int nr = last ? C : at0 == d[size_t(B)] ? B : at0 > d[size_t(B)] ? at(BC, B, C, l) : at(AB, A, B, l);
            if (!passed && at0 >= d[size_t(B)]) {  // the piece with B on its side
                add(left, right, B, l, flip);
                add(left, B, nl, l, flip);
                add(B, nr, nl, l, flip);
                passed = true;
            } else {
                add(left, right, nr, l, flip);
                add(left, nr, nl, l, flip);
            }
            if (last) break;
            left = nl, right = nr;
        }
    }
    weldCorners(c, 1e-9 * f.farthest);
    return c;
}

void finish(ON_Mesh& m)
{
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    m.Compact();
}

}  // namespace

// ================================================================ the triangles

namespace {
double edgeFor(double area, double spacing)
{
    const double even = std::sqrt(area / (0.433 * 50000)), least = std::sqrt(area / (0.433 * 180000));
    return spacing > 0 ? std::clamp(spacing / 3, least, even) : even;
}
}  // namespace

bool equalDistanceNeedsFiner(const EqualDistanceBase& b, double spacing)
{
    return !b.empty() && edgeFor(b.area, spacing) < 0.7 * b.edge;
}

EqualDistanceBase equalDistanceBase(const std::shared_ptr<const ON_Geometry>& g, double spacing, std::string* why)
{
    EqualDistanceBase b;
    b.source = g;
    TriMesh raw;
    if (const auto brep = brepOf(g)) {
        // Edges' points shared by the faces on both sides, so the distance runs on across them.
        MeshSettings s = meshQuality(*brep, 1);
        s.maxDeviation = std::max(1e-9, 2e-4 * brep->BoundingBox().Diagonal().Length());
        s.maxAngle = 8;
        raw = nodes::measure::trianglesOf(std::make_shared<ON_Mesh>(closedMesh(*brep, s)));
    } else if (g) {
        raw = nodes::measure::trianglesOf(g);
    }
    if (raw.t.empty()) {
        if (why) *why = tr("Pick a surface, polysurface, SubD or mesh.");
        return b;
    }
    b.area = areaOf(raw);
    ON_BoundingBox box;
    for (const auto& p : raw.v) box.Set(p, true);
    b.diagonal = box.Diagonal().Length();
    if (!(b.area > 0)) {
        if (why) *why = tr("The object has no area.");
        return {};
    }
    b.edge = edgeFor(b.area, spacing);
    ON_Mesh in;
    in.m_V.Reserve(int(raw.v.size()));
    for (const auto& p : raw.v) in.SetVertex(in.VertexCount(), p);
    for (const auto& t : raw.t) in.SetTriangle(in.FaceCount(), t[0], t[1], t[2]);
    auto tree = std::make_shared<RayTree>(raw);
    IsoRemeshSettings rs;
    rs.length = b.edge;
    rs.rounds = 3;
    rs.featureAngle = 30;
    rs.project = [tree](const ON_3dPoint& p) {
        ON_3dPoint at = p;
        tree->closest(p, &at);
        return at;
    };
    const ON_Mesh even = isotropicRemesh(in, rs);
    if (even.FaceCount() > 0) {
        b.mesh.v.reserve(size_t(even.VertexCount()));
        for (int i = 0; i < even.VertexCount(); ++i) b.mesh.v.push_back(even.Vertex(i));
        for (int i = 0; i < even.FaceCount(); ++i) {
            const ON_MeshFace& F = even.m_F[i];
            b.mesh.t.push_back({F.vi[0], F.vi[1], F.vi[2]});
            if (F.IsQuad()) b.mesh.t.push_back({F.vi[0], F.vi[2], F.vi[3]});
        }
        compact(b.mesh);
    } else {
        b.mesh = raw;
    }
    b.tree = std::make_shared<RayTree>(b.mesh);
    return b;
}

// ================================================================ the distance

EqualDistanceField equalDistanceField(const EqualDistanceBase& b, const EqualDistanceStarts& s, double smooth, std::string* why)
{
    EqualDistanceField f;
    if (b.empty()) return f;
    const TriMesh& m = b.mesh;
    std::vector<Seeds> seeds;
    for (const auto& start : s.starts) {
        Seeds own;
        auto seed = [&](const ON_3dPoint& p) {
            ON_3dPoint at;
            int t = -1;
            b.tree->closest(p, &at, &t);
            if (t < 0) return;
            for (int k : m.t[size_t(t)]) own.push_back({k, m.v[size_t(k)].DistanceTo(at)});
        };
        for (size_t i = 0; i < start.size(); ++i) {
            seed(start[i]);
            if (i + 1 == start.size()) break;
            const int n = std::clamp(int(std::ceil(start[i].DistanceTo(start[i + 1]) / (0.3 * b.edge))), 1, 20000);
            for (int k = 1; k < n; ++k) seed(start[i] + (double(k) / n) * (start[i + 1] - start[i]));
        }
        if (!own.empty()) seeds.push_back(std::move(own));
    }
    if (s.edges) {
        const Sides sides(m);
        Seeds own;
        for (size_t t = 0; t < m.t.size(); ++t)
            for (int k = 0; k < 3; ++k)
                if (sides.uses[size_t(sides.of[t][size_t(k)])] == 1)
                    own.push_back({m.t[t][size_t(k)], 0}), own.push_back({m.t[t][size_t((k + 1) % 3)], 0});
        if (own.empty() && seeds.empty()) {
            if (why) *why = tr("The object is closed: it has no open edges to start from. Click start points instead.");
            return f;
        }
        if (!own.empty()) seeds.push_back(std::move(own));
    }
    if (seeds.empty()) {
        if (why) *why = tr("Click a start point on the object.");
        return f;
    }
    const size_t nv = m.v.size();
    const Around around(m);
    Seeds all;
    for (const auto& o : seeds) all.insert(all.end(), o.begin(), o.end());
    std::vector<double> T(nv, kInf);
    std::vector<int> reached;
    march(m, around, all, nullptr, 0, T, reached);
    const bool apart = smooth <= 0 && seeds.size() > 1 && seeds.size() <= 400;
    f.mesh = m;
    if (!apart) {
        if (smooth > 0) smoothDistance(m, std::min(smooth, 100.0) / 100 * 0.12 * b.diagonal, all, T);
        f.distance = std::move(T);
    } else {
        // Each start's own front, a little way into its neighbours': the nearest start at each point, and the others' there.
        const double slack = 4 * b.edge;
        std::vector<std::vector<std::pair<int, double>>> near(nv);
        std::vector<double> own(nv, kInf);
        for (size_t i = 0; i < seeds.size(); ++i) {
            march(m, around, seeds[i], &T, slack, own, reached);
            for (int v : reached) near[size_t(v)].push_back({int(i), own[size_t(v)]});
            // Put back everything touched (settled points and their neighbours).
            for (int v : reached)
                for (int k = around.first[size_t(v)]; k < around.first[size_t(v) + 1]; ++k)
                    for (int w : m.t[size_t(around.tri[size_t(k)])]) own[size_t(w)] = kInf;
        }
        std::vector<int> whose(nv, -1);
        for (size_t v = 0; v < nv; ++v)
            for (const auto& [i, t] : near[v])
                if (whose[v] < 0 || t < T[v]) whose[v] = i, T[v] = t;
        auto from = [&](int v, int start) {
            for (const auto& [i, t] : near[size_t(v)])
                if (i == start) return t;
            return kInf;
        };
        f.distance = T;
        f.mesh.t.clear();
        std::unordered_map<std::uint64_t, int> met;
        auto meet = [&](int a, int c) {
            const auto [it, fresh] = met.emplace(pairKey(a, c), int(f.mesh.v.size()));
            if (fresh) {
                if (a > c) std::swap(a, c);
                const double aa = T[size_t(a)], ac = from(a, whose[size_t(c)]), cc = T[size_t(c)], ca = from(c, whose[size_t(a)]);
                double t = 0.5, d = (aa + cc) / 2;
                if (std::isfinite(ac) && std::isfinite(ca) && (ac - aa) + (ca - cc) > 0) {
                    t = std::clamp((ac - aa) / ((ac - aa) + (ca - cc)), 0.01, 0.99);
                    d = aa + t * (ca - aa);
                }
                f.mesh.v.push_back(m.v[size_t(a)] + t * (m.v[size_t(c)] - m.v[size_t(a)]));
                f.distance.push_back(d);
            }
            return it->second;
        };
        for (const auto& F : m.t) {
            const int w[3] = {whose[size_t(F[0])], whose[size_t(F[1])], whose[size_t(F[2])]};
            if (w[0] == w[1] && w[1] == w[2]) {
                f.mesh.t.push_back(F);
            } else if (w[0] != w[1] && w[1] != w[2] && w[2] != w[0]) {
                const int p[3] = {meet(F[0], F[1]), meet(F[1], F[2]), meet(F[2], F[0])};
                const int c = int(f.mesh.v.size());
                f.mesh.v.push_back(ON_3dPoint((f.mesh.v[size_t(p[0])] + f.mesh.v[size_t(p[1])] + f.mesh.v[size_t(p[2])]) / 3));
                f.distance.push_back(std::max({f.distance[size_t(p[0])], f.distance[size_t(p[1])], f.distance[size_t(p[2])]}));
                for (int k = 0; k < 3; ++k) {
                    f.mesh.t.push_back({F[size_t(k)], p[k], c});
                    f.mesh.t.push_back({F[size_t(k)], c, p[(k + 2) % 3]});
                }
            } else {
                const int k = w[1] == w[2] ? 0 : w[2] == w[0] ? 1 : 2;  // the corner on its own
                const int A = F[size_t(k)], B = F[size_t((k + 1) % 3)], C = F[size_t((k + 2) % 3)];
                const int ab = meet(A, B), ac = meet(A, C);
                f.mesh.t.push_back({A, ab, ac});
                f.mesh.t.push_back({ab, B, C});
                f.mesh.t.push_back({ab, C, ac});
            }
        }
    }
    for (double& d : f.distance) {
        if (!std::isfinite(d)) d = -1;
        f.farthest = std::max(f.farthest, d);
    }
    f.normal = offsetsOf(f.mesh, Around(f.mesh));
    if (!(f.farthest > 0)) {
        if (why) *why = tr("The starts cover the whole object: no distance is left to divide.");
        return {};
    }
    return f;
}

double equalDistanceSpacing(const EqualDistanceField& f, const EqualDistanceOptions& o)
{
    return o.spacing > 0 ? o.spacing : f.farthest / std::max(1, o.count);
}

// ================================================================ lines

std::vector<EqualDistanceLine> equalDistanceLines(const EqualDistanceField& f, double spacing)
{
    std::vector<EqualDistanceLine> out;
    if (f.empty() || !(spacing > 0)) return out;
    std::vector<double> levels;
    for (int k = 1; k * spacing < f.farthest * (1 - 1e-6) && k <= 5000; ++k) levels.push_back(k * spacing);
    const std::vector<double> d = offLevels(f, levels);
    const Sides sides(f.mesh);
    std::unordered_map<std::uint64_t, int> made;
    std::vector<ON_3dPoint> pts;
    std::vector<int> levelOf;
    std::vector<std::array<int, 2>> next;
    for (size_t t = 0; t < f.mesh.t.size(); ++t) {
        const auto& F = f.mesh.t[t];
        double lo = kInf, hi = -kInf;
        bool off = false;
        for (int k : F) off = off || f.distance[size_t(k)] < 0, lo = std::min(lo, d[size_t(k)]), hi = std::max(hi, d[size_t(k)]);
        if (off) continue;
        for (size_t l = size_t(std::lower_bound(levels.begin(), levels.end(), lo) - levels.begin()); l < levels.size() && levels[l] < hi; ++l) {
            int ends[2], n = 0;
            for (int k = 0; k < 3 && n < 2; ++k) {
                int a = F[size_t(k)], b = F[size_t((k + 1) % 3)];
                if ((d[size_t(a)] < levels[l]) == (d[size_t(b)] < levels[l])) continue;
                const auto [it, fresh] = made.emplace(std::uint64_t(std::uint32_t(sides.of[t][size_t(k)])) << 32 | std::uint32_t(l), int(pts.size()));
                if (fresh) {
                    if (a > b) std::swap(a, b);
                    pts.push_back(f.mesh.v[size_t(a)] + along(d[size_t(a)], d[size_t(b)], levels[l]) * (f.mesh.v[size_t(b)] - f.mesh.v[size_t(a)]));
                    levelOf.push_back(int(l) + 1);
                    next.push_back({-1, -1});
                }
                ends[n++] = it->second;
            }
            if (n < 2) continue;
            for (int k = 0; k < 2; ++k) {
                auto& e = next[size_t(ends[k])];
                (e[0] < 0 ? e[0] : e[1]) = ends[1 - k];
            }
        }
    }
    std::vector<unsigned char> used(pts.size(), 0);
    auto walk = [&](int from) {
        EqualDistanceLine line;
        line.level = levelOf[size_t(from)];
        int prev = -1, at = from;
        while (at >= 0 && !used[size_t(at)]) {
            used[size_t(at)] = 1;
            line.points.push_back(pts[size_t(at)]);
            const auto& e = next[size_t(at)];
            const int to = e[0] != prev && e[0] >= 0 && !used[size_t(e[0])] ? e[0] : e[1] != prev && e[1] >= 0 && !used[size_t(e[1])] ? e[1] : -1;
            if (to < 0 && line.points.size() > 2 && (e[0] == from || e[1] == from)) line.closed = true;
            prev = at, at = to;
        }
        if (line.closed) line.points.push_back(line.points.front());
        if (line.points.size() > 1) out.push_back(std::move(line));
    };
    for (size_t i = 0; i < pts.size(); ++i)
        if (!used[i] && next[i][1] < 0) walk(int(i));
    for (size_t i = 0; i < pts.size(); ++i)
        if (!used[i]) walk(int(i));
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.level < b.level; });
    return out;
}

std::unique_ptr<ON_Curve> equalDistanceCurve(const EqualDistanceLine& l, const EqualDistanceBase& b)
{
    // Points closer together than a part of a triangle thinned out; then folds found by the way the line runs before and
    // after each point.
    const double step = 0.6 * b.edge;
    std::vector<ON_3dPoint> raw = l.points;
    if (l.closed) raw.pop_back();
    const int nr = int(raw.size());
    double length = 0;
    for (size_t i = 0; i + 1 < l.points.size(); ++i) length += l.points[i].DistanceTo(l.points[i + 1]);
    if (nr < 2 || length < 1e-9 * b.diagonal) return nullptr;
    auto ahead = [&](int i, int way) {  // the point about a triangle and a half on (or the line's end)
        double went = 0;
        int at = i;
        for (int k = 0; k < nr && went < 1.5 * b.edge; ++k) {
            int to = at + way;
            if (l.closed) to = (to + nr) % nr;
            else if (to < 0 || to >= nr) break;
            went += raw[size_t(at)].DistanceTo(raw[size_t(to)]);
            at = to;
        }
        return at;
    };
    const bool room = length > 6 * b.edge;
    std::vector<double> turn(size_t(nr), 0);
    for (int i = 0; i < nr && room; ++i) {
        if (!l.closed && (i == 0 || i == nr - 1)) continue;
        const ON_3dVector u = raw[size_t(i)] - raw[size_t(ahead(i, -1))], v = raw[size_t(ahead(i, 1))] - raw[size_t(i)];
        const double m = u.Length() * v.Length();
        if (m > 0) turn[size_t(i)] = std::acos(std::clamp((u * v) / m, -1.0, 1.0));
    }
    std::vector<char> fold(size_t(nr), 0);
    for (int i = 0; i < nr; ++i) {
        if (turn[size_t(i)] < 35 * ON_PI / 180) continue;
        bool most = true;
        for (int way : {-1, 1}) {
            const int end = ahead(i, way);
            for (int k = i; k != end && most;) {
                k += way;
                if (l.closed) k = (k + nr) % nr;
                if (turn[size_t(k)] > turn[size_t(i)] || (turn[size_t(k)] == turn[size_t(i)] && k < i)) most = false;
            }
        }
        fold[size_t(i)] = most;
    }
    // Onto the exact surface. The point is within a hair of it already, so the nearest of the faces' surfaces is the place;
    // asking where each is trimmed would take most of the time.
    const auto brep = brepOf(b.source);
    std::vector<ON_BoundingBox> boxes;
    for (int i = 0; brep && i < brep->m_F.Count(); ++i) boxes.push_back(brep->m_F[i].BoundingBox());
    auto onSurface = [&](const ON_3dPoint& p) {
        ON_3dPoint best = p;
        double least = 0.2 * b.edge;
        for (size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i].MinimumDistanceTo(p) > least) continue;
            const ON_Surface* srf = brep->m_F[int(i)].SurfaceOf();
            double u = 0, v = 0;
            if (const double d = srf ? nearestOnSurface(*srf, p, u, v) : kInf; d < least) least = d, best = srf->PointAt(u, v);
        }
        return best;
    };
    // Pieces between folds.
    int first = 0;
    bool anyFold = false;
    for (int i = 0; i < nr; ++i)
        if (fold[size_t(i)]) {
            if (!anyFold) first = i;
            anyFold = true;
        }
    std::vector<std::vector<ON_3dPoint>> pieces(1);
    const int total = l.closed ? nr + 1 : nr, begin = l.closed ? first : 0;
    for (int k = 0; k < total; ++k) {
        const int i = (begin + k) % nr;
        const bool end = k == 0 || k == total - 1;
        auto& p = pieces.back();
        if (end || fold[size_t(i)]) {
            // The point before an end is dropped when it nearly touches it.
            if (p.size() > 1 && p.back().DistanceTo(raw[size_t(i)]) < 0.5 * step) p.pop_back();
            p.push_back(raw[size_t(i)]);
            if (!end) pieces.push_back({raw[size_t(i)]});
        } else if (p.back().DistanceTo(raw[size_t(i)]) >= step) {
            p.push_back(raw[size_t(i)]);
        }
    }
    for (auto& p : pieces)
        for (auto& q : p) q = onSurface(q);
    const bool mesh = ON_Mesh::Cast(b.source.get()) != nullptr;
    if (mesh) {
        ON_Polyline pl;
        for (const auto& p : pieces)
            for (const auto& q : p)
                if (pl.Count() == 0 || (*pl.Last()).DistanceTo(q) > 1e-9 * b.diagonal) pl.Append(q);
        if (l.closed && pl.Count() > 3) *pl.Last() = pl[0];
        return pl.Count() >= 2 ? std::make_unique<ON_PolylineCurve>(pl) : nullptr;
    }
    if (l.closed && !anyFold && pieces[0].size() > 4) {
        std::vector<ON_3dPoint> p = pieces[0];
        p.pop_back();
        if (auto c = uniformInterpolation(p, true)) return c;
    }
    auto poly = std::make_unique<ON_PolyCurve>();
    for (const auto& p : pieces) {
        if (p.size() < 2 || p.front().DistanceTo(p.back()) + (p.size() > 2 ? 1e-6 : 0.0) * b.diagonal < 1e-9 * b.diagonal) continue;
        std::unique_ptr<ON_Curve> c;
        if (p.size() == 2) c = std::make_unique<ON_LineCurve>(p[0], p[1]);
        else c = uniformInterpolation(p, false);
        if (c) poly->Append(c.release());
    }
    if (poly->Count() == 0) return nullptr;
    if (poly->Count() == 1) return std::unique_ptr<ON_Curve>(poly->HarvestSegment(0));
    return poly;
}

// ================================================================ strips

ON_Color equalDistanceColor(int band, int colors)
{
    static const ON_Color two[] = {ON_Color(196, 52, 46), ON_Color(214, 216, 220)};
    static const ON_Color many[] = {ON_Color(196, 52, 46),  ON_Color(238, 182, 66), ON_Color(46, 125, 140), ON_Color(232, 228, 214),
                                    ON_Color(92, 70, 140),  ON_Color(226, 120, 58), ON_Color(70, 150, 98),  ON_Color(44, 62, 102),
                                    ON_Color(222, 142, 158), ON_Color(150, 190, 200), ON_Color(140, 92, 60), ON_Color(120, 124, 130)};
    colors = std::clamp(colors, 1, 12);
    return colors <= 2 ? two[band % colors] : many[band % colors];
}

std::vector<EqualDistanceStrip> equalDistanceStrips(const EqualDistanceField& f, const EqualDistanceOptions& o)
{
    std::vector<EqualDistanceStrip> out;
    const double s = equalDistanceSpacing(f, o);
    if (f.empty() || !(s > 0)) return out;
    const double w = std::clamp(o.stripWidth, 1.0, 100.0) / 100;
    const bool gaps = w < 1 - 1e-9;
    std::vector<double> levels;
    const double end = f.farthest * (1 - 1e-6);
    for (int k = 0; k * s < end && k <= 5000; ++k) {
        if (k > 0) levels.push_back(k * s);
        if (gaps && (k + w) * s < end) levels.push_back((k + w) * s);
    }
    const Cut c = cutAt(f, levels);
    auto stripOf = [&](size_t t) { return c.band[t] < 0 ? -1 : !gaps ? c.band[t] : c.band[t] % 2 == 0 ? c.band[t] / 2 : -1; };
    // Triangles of one strip that share a point are one piece. A point on a level belongs to the bands on both sides, so
    // pieces are found per strip and point.
    std::unordered_map<std::uint64_t, int> at;
    std::vector<int> parent(c.mesh.t.size());
    std::iota(parent.begin(), parent.end(), 0);
    for (size_t t = 0; t < c.mesh.t.size(); ++t) {
        const int k = stripOf(t);
        if (k < 0) continue;
        for (int v : c.mesh.t[t]) {
            const auto [it, fresh] = at.emplace(std::uint64_t(std::uint32_t(k)) << 32 | std::uint32_t(v), int(t));
            if (!fresh) parent[size_t(findRoot(parent, int(t)))] = findRoot(parent, it->second);
        }
    }
    std::unordered_map<int, int> index;
    std::vector<std::vector<int>> tris;
    for (size_t t = 0; t < c.mesh.t.size(); ++t) {
        const int k = stripOf(t);
        if (k < 0) continue;
        const auto [it, fresh] = index.emplace(findRoot(parent, int(t)), int(tris.size()));
        if (fresh) tris.emplace_back(), out.push_back({ON_Mesh(), k});
        tris[size_t(it->second)].push_back(int(t));
    }
    const double speck = 1e-4 * s * s;
    for (size_t i = 0; i < tris.size(); ++i) {
        ON_Mesh& m = out[i].mesh;
        std::unordered_map<int, int> map;
        double area = 0;
        std::vector<int> base;
        for (int t : tris[i]) {
            int q[3];
            for (int k = 0; k < 3; ++k) {
                const int v = c.mesh.t[size_t(t)][size_t(k)];
                const auto [it, fresh] = map.emplace(v, int(base.size()));
                if (fresh) base.push_back(v), m.SetVertex(int(base.size()) - 1, c.mesh.v[size_t(v)]);
                q[k] = it->second;
            }
            area += cross(m.Vertex(q[0]), m.Vertex(q[1]), m.Vertex(q[2])).Length() / 2;
            m.SetTriangle(m.FaceCount(), q[0], q[1], q[2]);
        }
        if (area < speck) {
            m = ON_Mesh();
            continue;
        }
        if (o.thickness > 0) {
            const int n = int(base.size()), nf = m.FaceCount();
            std::unordered_map<std::uint64_t, int> open;
            for (int k = 0; k < nf; ++k)
                for (int e = 0; e < 3; ++e) ++open[pairKey(m.m_F[k].vi[e], m.m_F[k].vi[(e + 1) % 3])];
            for (int k = 0; k < n; ++k) m.SetVertex(n + k, m.Vertex(k));
            for (int k = 0; k < n; ++k) m.SetVertex(k, m.Vertex(k) + o.thickness * c.normal[size_t(base[size_t(k)])]);
            for (int k = 0; k < nf; ++k) {
                const ON_MeshFace F = m.m_F[k];
                m.SetTriangle(m.FaceCount(), n + F.vi[0], n + F.vi[2], n + F.vi[1]);
                for (int e = 0; e < 3; ++e) {
                    const int a = F.vi[e], b = F.vi[(e + 1) % 3];
                    if (open[pairKey(a, b)] == 1) m.SetQuad(m.FaceCount(), n + a, n + b, b, a);
                }
            }
        }
        finish(m);
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const auto& x) { return x.mesh.FaceCount() == 0; }), out.end());
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.band < b.band; });
    return out;
}

// ================================================================ relief

ON_Mesh equalDistanceRelief(const EqualDistanceField& f, const EqualDistanceOptions& o)
{
    ON_Mesh m;
    const double s = equalDistanceSpacing(f, o);
    if (f.empty() || !(s > 0)) return m;
    const double w = std::clamp(o.reliefWidth, 1.0, 99.0) / 100, H = o.height != 0 ? o.height : s / 5;
    const bool round = o.profile == EqualDistanceProfile::Round;
    const int steps = round ? 6 : 1;
    std::vector<double> levels, heights;  // heights: of the round profile at each level
    const double end = f.farthest * (1 - 1e-6);
    bool full = false;
    for (int k = 0; k * s < end && k <= 5000 && !full; ++k)
        for (int i = k == 0 && !round ? 1 : 0; i <= steps; ++i) {
            const double u = round ? (1 - std::cos(ON_PI * i / steps)) / 2 : double(i);
            const double at = (k + w * u) * s;
            if (at <= 0) continue;
            if (at >= end) {
                full = true;
                break;
            }
            levels.push_back(at);
            heights.push_back(round && i > 0 && i < steps ? H * std::sin(ON_PI * i / steps) : 0);
        }
    const Cut c = cutAt(f, levels);
    const int nv = int(c.mesh.v.size());
    // Square: a triangle is up or down, and a point on a level is in both places. Round: each point has its height.
    auto isUp = [&](size_t t) { return !round && c.band[t] >= 0 && c.band[t] % 2 == 0; };
    std::vector<double> height(size_t(nv), 0);
    if (round)
        for (int v = 0; v < nv; ++v) {
            if (c.level[size_t(v)] >= 0) {
                height[size_t(v)] = heights[size_t(c.level[size_t(v)])];
            } else if (const double d = f.distance[size_t(v)]; d >= 0) {
                const double u = (d / s - std::floor(d / s)) / w;
                if (u < 1) height[size_t(v)] = H * std::sin(std::acos(std::clamp(1 - 2 * u, -1.0, 1.0)));
            }
        }
    std::vector<std::array<int, 3>> place(size_t(nv), {-1, -1, -1});  // down (or round), up, back
    auto vertex = [&](int v, int which) {
        int& i = place[size_t(v)][size_t(which)];
        if (i < 0) {
            i = m.VertexCount();
            const double h = which == 1 ? H : which == 0 ? height[size_t(v)] : -o.thickness;
            m.SetVertex(i, c.mesh.v[size_t(v)] + h * c.normal[size_t(v)]);
        }
        return i;
    };
    std::unordered_map<std::uint64_t, std::array<int, 2>> sides;  // the triangles on each side
    for (size_t t = 0; t < c.mesh.t.size(); ++t) {
        const auto& F = c.mesh.t[t];
        const int up = isUp(t);
        const int corners[3] = {vertex(F[0], up), vertex(F[1], up), vertex(F[2], up)};  // made in this order on every system
        m.SetTriangle(m.FaceCount(), corners[0], corners[1], corners[2]);
        for (int k = 0; k < 3; ++k) {
            auto [it, fresh] = sides.emplace(pairKey(F[size_t(k)], F[size_t((k + 1) % 3)]), std::array<int, 2>{int(t), -1});
            if (!fresh) it->second[1] = int(t);
        }
    }
    const bool back = o.thickness > 0;
    for (size_t t = 0; t < c.mesh.t.size(); ++t) {
        const auto& F = c.mesh.t[t];
        for (int k = 0; k < 3; ++k) {
            const int a = F[size_t(k)], b = F[size_t((k + 1) % 3)];
            const auto& e = sides[pairKey(a, b)];
            const int other = e[0] == int(t) ? e[1] : e[0];
            if (other >= 0) {
                if (isUp(t) && !isUp(size_t(other))) {
                    const int corners[4] = {vertex(a, 0), vertex(b, 0), vertex(b, 1), vertex(a, 1)};
                    m.SetQuad(m.FaceCount(), corners[0], corners[1], corners[2], corners[3]);
                }
                continue;
            }
            if (!back) continue;
            // The rim: from the back up to this band, through the other height where the point has one between.
            auto column = [&](int v) {
                std::vector<std::pair<double, int>> z = {{-o.thickness, vertex(v, 2)}};
                for (int which : {0, 1})
                    if (place[size_t(v)][size_t(which)] >= 0) z.push_back({which ? H : height[size_t(v)], place[size_t(v)][size_t(which)]});
                std::sort(z.begin(), z.end());
                std::vector<int> i;
                const int top = vertex(v, isUp(t));
                for (const auto& [h, at] : z) {
                    i.push_back(at);
                    if (at == top) break;
                }
                return i;
            };
            const std::vector<int> A = column(a), B = column(b);
            size_t i = 0, j = 0;
            while (i + 1 < A.size() || j + 1 < B.size()) {
                if (j + 1 < B.size() && (i + 1 >= A.size() || A.size() - i <= B.size() - j)) m.SetTriangle(m.FaceCount(), A[i], B[j], B[j + 1]), ++j;
                else m.SetTriangle(m.FaceCount(), A[i], B[j], A[i + 1]), ++i;
            }
        }
    }
    if (back)
        for (const auto& F : c.mesh.t) {
            const int corners[3] = {vertex(F[0], 2), vertex(F[2], 2), vertex(F[1], 2)};
            m.SetTriangle(m.FaceCount(), corners[0], corners[1], corners[2]);
        }
    finish(m);
    // Where a band's side meets the flat (and all of a square profile) the surface's own normal, not the mean with the
    // side's, which would shade the flat unevenly; the display gives the steep faces theirs.
    if (m.m_N.Count() == m.VertexCount())
        for (int v = 0; v < nv; ++v)
            for (int which = 0; which < 3; ++which) {
                const int i = place[size_t(v)][size_t(which)];
                if (i < 0 || (round && which == 0 && height[size_t(v)] != 0)) continue;
                ON_3dVector n = which == 2 ? -c.normal[size_t(v)] : c.normal[size_t(v)];
                if (n.Unitize()) m.m_N[i] = ON_3fVector(n);  // the offset is longer than 1 at a sharp edge
            }
    return m;
}

}  // namespace dn
