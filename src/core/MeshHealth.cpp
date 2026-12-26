// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54C: a mesh's health (see MeshHealth.h).

#include "core/MeshHealth.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <numeric>
#include <thread>
#include <unordered_map>
#include <vector>

namespace dn {

namespace {

using Tri = std::array<int, 3>;

int findRoot(std::vector<int>& p, int a)
{
    while (p[size_t(a)] != a) a = p[size_t(a)] = p[size_t(p[size_t(a)])];
    return a;
}

// Whether segment pq passes through the inside of triangle abc (not just touching an edge or a corner).
bool segmentHits(const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double eps)
{
    const ON_3dVector d = q - p, e1 = b - a, e2 = c - a;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = ON_DotProduct(e1, h);
    // Parallel (coplanar overlaps are not counted). Told by the angle, not by the bare number: of a segment lying in the
    // triangle's plane the number is what rounding leaves (1e-17 at a size of 1, never under 1e-30), and what was worked
    // out from it then was chance: the triangles of a flat wall meshed in rows (a membrane with a thickness) were counted
    // as passing through each other, 63 times on one wall.
    if (std::abs(det) <= 1e-9 * d.Length() * e1.Length() * e2.Length()) return false;
    const double f = 1.0 / det;
    const ON_3dVector s = p - a;
    const double u = f * ON_DotProduct(s, h);
    if (u <= eps || u >= 1 - eps) return false;
    const ON_3dVector qv = ON_CrossProduct(s, e1);
    const double v = f * ON_DotProduct(d, qv);
    if (v <= eps || u + v >= 1 - eps) return false;
    const double t = f * ON_DotProduct(e2, qv);
    return t > eps && t < 1 - eps;
}

bool trianglesCross(const std::array<ON_3dPoint, 3>& A, const std::array<ON_3dPoint, 3>& B)
{
    const double eps = 1e-9;
    for (int k = 0; k < 3; ++k) {
        if (segmentHits(A[size_t(k)], A[size_t((k + 1) % 3)], B[0], B[1], B[2], eps)) return true;
        if (segmentHits(B[size_t(k)], B[size_t((k + 1) % 3)], A[0], A[1], A[2], eps)) return true;
    }
    return false;
}

}  // namespace

std::string MeshHealth::text() const
{
    char buf[512];
    std::snprintf(buf, sizeof buf, "%d shell(s), %d open edge(s), %d non-manifold edge(s), %d%s self-intersection(s), %s", shells, openEdges,
                  nonManifoldEdges, selfIntersections, intersectionsCapped ? "+" : "",
                  inconsistentShells ? (std::to_string(inconsistentShells) + " shell(s) with flipped faces").c_str() : "normals consistent");
    std::string t = buf;
    if (sheets) {
        std::snprintf(buf, sizeof buf, "; %d open sheet(s) with no thickness (suggested Thickness %.3g)", sheets, suggestedThickness);
        t += buf;
    }
    t += closedSolid() && selfIntersections == 0 ? "; a closed solid" : "";
    return t;
}

MeshHealth meshHealth(const ON_Mesh& m, int cells, int maxIntersections)
{
    const auto t0 = std::chrono::steady_clock::now();
    MeshHealth h;
    // Points welded by place, faces as triangles.
    std::vector<ON_3dPoint> P;
    std::vector<int> id(size_t(m.VertexCount()));
    {
        std::unordered_map<std::uint64_t, std::vector<int>> at;
        auto key = [](const ON_3dPoint& p) {
            std::uint64_t k = 1469598103934665603ull;
            for (double x : {p.x, p.y, p.z}) {
                std::uint64_t b;
                std::memcpy(&b, &x, 8);
                k = (k ^ b) * 1099511628211ull;
            }
            return k;
        };
        for (int v = 0; v < m.VertexCount(); ++v) {
            const ON_3dPoint p = m.Vertex(v);
            auto& list = at[key(p)];
            int found = -1;
            for (int c : list)
                if (P[size_t(c)] == p) found = c;
            if (found < 0) found = int(P.size()), P.push_back(p), list.push_back(found);
            id[size_t(v)] = found;
        }
    }
    std::vector<Tri> T;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        auto push = [&](int a, int b, int c) {
            if (a != b && b != c && a != c) T.push_back({a, b, c});
        };
        push(id[size_t(mf.vi[0])], id[size_t(mf.vi[1])], id[size_t(mf.vi[2])]);
        if (mf.IsQuad()) push(id[size_t(mf.vi[0])], id[size_t(mf.vi[2])], id[size_t(mf.vi[3])]);
    }
    h.faces = int(T.size());
    if (T.empty()) return h;
    // Edges: (small, large) -> the faces using it and the way each runs it.
    std::unordered_map<std::uint64_t, std::vector<std::pair<int, bool>>> edges;
    edges.reserve(T.size() * 2);
    for (size_t t = 0; t < T.size(); ++t)
        for (int e = 0; e < 3; ++e) {
            const int a = T[t][size_t(e)], b = T[t][size_t((e + 1) % 3)];
            const std::uint64_t k = (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b));
            edges[k].emplace_back(int(t), a < b);
        }
    std::vector<int> parent(T.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::vector<char> openShell(T.size(), 0), flipped(T.size(), 0);
    std::vector<std::pair<int, int>> sameWay;
    for (const auto& [k, us] : edges) {
        (void)k;
        if (us.size() == 1) ++h.openEdges, openShell[size_t(us[0].first)] = 1;
        if (us.size() > 2) ++h.nonManifoldEdges;
        for (size_t i = 1; i < us.size(); ++i) parent[size_t(findRoot(parent, us[i].first))] = findRoot(parent, us[0].first);
        if (us.size() == 2 && us[0].second == us[1].second) sameWay.emplace_back(us[0].first, us[1].first);
    }
    std::map<int, int> shellOpen, shellFlip;
    for (size_t t = 0; t < T.size(); ++t) {
        const int r = findRoot(parent, int(t));
        shellOpen[r] |= openShell[t];
    }
    for (const auto& [a, b] : sameWay) shellFlip[findRoot(parent, a)] = 1;
    h.shells = int(shellOpen.size());
    h.inconsistentShells = int(shellFlip.size());
    for (const auto& [r, open] : shellOpen) h.sheets += open ? 1 : 0;
    // Self-intersections: faces in a grid of cells about two mean edges across, each pair tested once (in the first cell
    // both are in).
    ON_BoundingBox box;
    for (const ON_3dPoint& p : P) box.Set(p, true);
    double mean = 0;
    for (const Tri& t : T) mean += P[size_t(t[0])].DistanceTo(P[size_t(t[1])]);
    mean /= double(T.size());
    const double longest = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z, 1e-12});
    double cell = std::max(2 * mean, longest / 256);
    auto cellOf = [&](double x, double lo) { return int(std::floor((x - lo) / cell)); };
    struct Range {
        std::array<int, 3> lo, hi;
    };
    std::vector<Range> R(T.size());
    std::unordered_map<std::uint64_t, std::vector<int>> grid;
    auto ckey = [](int i, int j, int k) { return (std::uint64_t(std::uint32_t(i) & 0x1fffff) << 42) | (std::uint64_t(std::uint32_t(j) & 0x1fffff) << 21) | (std::uint32_t(k) & 0x1fffff); };
    for (size_t t = 0; t < T.size(); ++t) {
        ON_BoundingBox b;
        for (int c : T[t]) b.Set(P[size_t(c)], true);
        Range& r = R[t];
        for (int d = 0; d < 3; ++d) r.lo[size_t(d)] = cellOf(b.m_min[d], box.m_min[d]), r.hi[size_t(d)] = cellOf(b.m_max[d], box.m_min[d]);
        long long n = 1;
        for (int d = 0; d < 3; ++d) n *= (r.hi[size_t(d)] - r.lo[size_t(d)] + 1);
        if (n > 4096) continue;  // a huge face: left out of the test
        for (int i = r.lo[0]; i <= r.hi[0]; ++i)
            for (int j = r.lo[1]; j <= r.hi[1]; ++j)
                for (int k = r.lo[2]; k <= r.hi[2]; ++k) grid[ckey(i, j, k)].push_back(int(t));
    }
    std::vector<std::pair<std::uint64_t, const std::vector<int>*>> cellsList;
    cellsList.reserve(grid.size());
    for (const auto& [k, v] : grid)
        if (v.size() > 1) cellsList.emplace_back(k, &v);
    std::atomic<int> found{0};
    std::atomic<size_t> next{0};
    auto work = [&] {
        for (size_t ci; (ci = next.fetch_add(1)) < cellsList.size();) {
            if (found.load() >= maxIntersections) return;
            const std::uint64_t k = cellsList[ci].first;
            const int ci0 = int((k >> 42) & 0x1fffff), cj0 = int((k >> 21) & 0x1fffff), ck0 = int(k & 0x1fffff);
            const auto& v = *cellsList[ci].second;
            for (size_t x = 0; x < v.size(); ++x)
                for (size_t y = x + 1; y < v.size(); ++y) {
                    const Tri& a = T[size_t(v[x])];
                    const Tri& b = T[size_t(v[y])];
                    bool shares = false;
                    for (int p : a)
                        for (int q : b) shares = shares || p == q;
                    if (shares) continue;
                    const Range& ra = R[size_t(v[x])];
                    const Range& rb = R[size_t(v[y])];
                    const int fi = std::max(ra.lo[0], rb.lo[0]) & 0x1fffff, fj = std::max(ra.lo[1], rb.lo[1]) & 0x1fffff,
                              fk = std::max(ra.lo[2], rb.lo[2]) & 0x1fffff;
                    if (fi != ci0 || fj != cj0 || fk != ck0) continue;  // tested in the first cell both are in
                    if (trianglesCross({P[size_t(a[0])], P[size_t(a[1])], P[size_t(a[2])]}, {P[size_t(b[0])], P[size_t(b[1])], P[size_t(b[2])]})) {
                        if (found.fetch_add(1) + 1 >= maxIntersections) return;
                    }
                }
        }
    };
    const unsigned nt = std::max(1u, std::min(16u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned i = 0; i < nt; ++i) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    h.selfIntersections = std::min(found.load(), maxIntersections);
    h.intersectionsCapped = found.load() >= maxIntersections;
    if (h.sheets) h.suggestedThickness = 3.0 * longest / std::clamp(cells, 8, 400);
    h.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return h;
}

}  // namespace dn
