// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// ShrinkWrap (docs/commands/remesh_ngons.md). See ShrinkWrap.h for the way it works.
#include "core/ShrinkWrap.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "core/MeshReduce.h"
#include "core/MeshWeld.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

}  // namespace

double shrinkWrapDefaultEdge(const ON_BoundingBox& box)
{
    // Batch 29B (docs/commands/mcp_ai_round3.md): a fortieth (was a hundredth, tens of thousands of faces for a box).
    return box.IsValid() ? box.Diagonal().Length() / 40 : 0;
}

ON_Mesh shrinkWrap(const std::vector<const ON_Mesh*>& meshes, const std::vector<ON_3dPoint>& points,
                   const ShrinkWrapSettings& S, std::string& why, const std::function<bool(double)>& progress)
{
    auto go = [&](double f) { return !progress || progress(f); };
    auto cancelled = [&] {
        why = "Cancelled.";
        return ON_Mesh();
    };
    // The pieces as triangles, their box, whether all are closed.
    std::vector<std::array<P3, 3>> tris;
    ON_BoundingBox box;
    bool allClosed = points.empty();
    for (const ON_Mesh* m : meshes) {
        if (!m) continue;
        allClosed = allClosed && m->IsClosed();
        for (int f = 0; f < m->m_F.Count(); ++f) {
            const ON_MeshFace& F = m->m_F[f];
            tris.push_back({m->Vertex(F.vi[0]), m->Vertex(F.vi[1]), m->Vertex(F.vi[2])});
            if (F.IsQuad()) tris.push_back({m->Vertex(F.vi[0]), m->Vertex(F.vi[2]), m->Vertex(F.vi[3])});
        }
        for (int v = 0; v < m->m_V.Count(); ++v) box.Set(m->Vertex(v), box.IsValid());
    }
    for (const P3& p : points) box.Set(p, box.IsValid());
    if (!box.IsValid() || (tris.empty() && points.empty())) {
        why = "Nothing to wrap.";
        return ON_Mesh();
    }
    const double diag = std::max(box.Diagonal().Length(), 1e-9);
    const double L = S.targetEdgeLength > 0 ? S.targetEdgeLength : shrinkWrapDefaultEdge(box);
    double h = L / 2;
    const double off0 = std::max(0.0, S.offset);
    auto sizes = [&](double step, double& R, double& off, size_t& nx, size_t& ny, size_t& nz) {
        off = allClosed ? off0 : std::max(off0, step);
        R = off + (S.fillHoles ? 4 : 1.5) * step;
        const double pad = R + 3 * step;
        nx = size_t(std::ceil((box.m_max.x - box.m_min.x + 2 * pad) / step)) + 1;
        ny = size_t(std::ceil((box.m_max.y - box.m_min.y + 2 * pad) / step)) + 1;
        nz = size_t(std::ceil((box.m_max.z - box.m_min.z + 2 * pad) / step)) + 1;
    };
    double R = 0, off = 0;
    size_t nx = 0, ny = 0, nz = 0;
    sizes(h, R, off, nx, ny, nz);
    const double maxNodes = 24e6;
    while (double(nx) * double(ny) * double(nz) > maxNodes) {
        h *= 1.15;
        sizes(h, R, off, nx, ny, nz);
    }
    const double pad = R + 3 * h;
    const P3 origin = box.m_min - V3(pad, pad, pad);
    const size_t N = nx * ny * nz;
    auto at = [&](size_t i, size_t j, size_t k) { return (k * ny + j) * nx + i; };
    auto node = [&](size_t i, size_t j, size_t k) { return origin + V3(double(i) * h, double(j) * h, double(k) * h); };
    if (!go(0.05)) return cancelled();

    // Grid points within a step of the pieces.
    const float inf = std::numeric_limits<float>::max();
    std::vector<float> f(N, inf);
    auto cellOf = [&](double v, double o) { return long(std::floor((v - o) / h)); };
    auto clampIdx = [](long v, size_t n) { return size_t(std::clamp(v, 0L, long(n) - 1)); };
    const double reach = h;
    size_t done = 0;
    for (const auto& t : tris) {
        if ((++done & 0xffff) == 0 && !go(0.05 + 0.25 * double(done) / double(tris.size()))) return cancelled();
        ON_BoundingBox b;
        for (const P3& p : t) b.Set(p, b.IsValid());
        const size_t i0 = clampIdx(cellOf(b.m_min.x - reach, origin.x), nx), i1 = clampIdx(cellOf(b.m_max.x + reach, origin.x) + 1, nx);
        const size_t j0 = clampIdx(cellOf(b.m_min.y - reach, origin.y), ny), j1 = clampIdx(cellOf(b.m_max.y + reach, origin.y) + 1, ny);
        const size_t k0 = clampIdx(cellOf(b.m_min.z - reach, origin.z), nz), k1 = clampIdx(cellOf(b.m_max.z + reach, origin.z) + 1, nz);
        for (size_t k = k0; k <= k1; ++k)
            for (size_t j = j0; j <= j1; ++j)
                for (size_t i = i0; i <= i1; ++i) {
                    float& c = f[at(i, j, k)];
                    if (c == 0) continue;
                    const P3 p = node(i, j, k);
                    if (p.DistanceTo(closestOnTriangle(p, t[0], t[1], t[2])) <= reach) c = 0;
                }
    }
    for (const P3& q : points) {
        const size_t i0 = clampIdx(cellOf(q.x - reach, origin.x), nx), i1 = clampIdx(cellOf(q.x + reach, origin.x) + 1, nx);
        const size_t j0 = clampIdx(cellOf(q.y - reach, origin.y), ny), j1 = clampIdx(cellOf(q.y + reach, origin.y) + 1, ny);
        const size_t k0 = clampIdx(cellOf(q.z - reach, origin.z), nz), k1 = clampIdx(cellOf(q.z + reach, origin.z) + 1, nz);
        for (size_t k = k0; k <= k1; ++k)
            for (size_t j = j0; j <= j1; ++j)
                for (size_t i = i0; i <= i1; ++i)
                    if (node(i, j, k).DistanceTo(q) <= reach) f[at(i, j, k)] = 0;
    }
    if (!go(0.3)) return cancelled();
    // Distance to the pieces (in steps, squared), then the outside: reached from the grid's border staying further
    // than R from the pieces.
    squaredDistanceTransform(f, nx, ny, nz);
    if (!go(0.4)) return cancelled();
    const float R2 = float((R / h) * (R / h));
    std::vector<char> outside(N, 0);
    std::vector<size_t> stack;
    auto seed = [&](size_t i, size_t j, size_t k) {
        const size_t id = at(i, j, k);
        if (!outside[id] && f[id] > R2) {
            outside[id] = 1;
            stack.push_back(id);
        }
    };
    for (size_t k = 0; k < nz; ++k)
        for (size_t j = 0; j < ny; ++j) seed(0, j, k), seed(nx - 1, j, k);
    for (size_t k = 0; k < nz; ++k)
        for (size_t i = 0; i < nx; ++i) seed(i, 0, k), seed(i, ny - 1, k);
    for (size_t j = 0; j < ny; ++j)
        for (size_t i = 0; i < nx; ++i) seed(i, j, 0), seed(i, j, nz - 1);
    while (!stack.empty()) {
        const size_t id = stack.back();
        stack.pop_back();
        const size_t i = id % nx, j = (id / nx) % ny, k = id / (nx * ny);
        if (i > 0) seed(i - 1, j, k);
        if (i + 1 < nx) seed(i + 1, j, k);
        if (j > 0) seed(i, j - 1, k);
        if (j + 1 < ny) seed(i, j + 1, k);
        if (k > 0) seed(i, j, k - 1);
        if (k + 1 < nz) seed(i, j, k + 1);
    }
    if (!go(0.5)) return cancelled();
    // Distance to the outside; the wrap where it is R - off.
    for (size_t id = 0; id < N; ++id) f[id] = outside[id] ? 0.0f : inf;
    outside.clear();
    outside.shrink_to_fit();
    squaredDistanceTransform(f, nx, ny, nz);
    if (!go(0.6)) return cancelled();
    // The outside's edge lies about R + 1.5 steps from the pieces (the grid points marked "near" reach a step out, and
    // the first grid point past R is half a step further on average).
    const double level = (R + 1.5 * h - off) / h;
    for (size_t id = 0; id < N; ++id) {
        float v = float(std::sqrt(double(f[id])) - level);
        if (v == 0) v = -1e-6f;
        f[id] = v;  // > 0 inside the wrap
    }

    // The surface where the values cross 0 (cubes cut into six tetrahedra, so it closes up).
    ScalarGrid grid;
    grid.origin = origin;
    grid.h = h;
    grid.nx = nx, grid.ny = ny, grid.nz = nz;
    grid.v = std::move(f);
    ON_Mesh out = isoSurface(grid, 0, [&](double x) { return go(0.6 + 0.2 * x); });
    if (out.m_F.Count() == 0 && !go(0.8)) return cancelled();
    grid.v.clear();
    grid.v.shrink_to_fit();
    if (out.m_F.Count() == 0) {
        why = "The wrap came out empty; try a smaller TargetEdgeLength.";
        return ON_Mesh();
    }
    if (!go(0.82)) return cancelled();
    taubinSmooth(out, std::max(0, S.smoothing));
    if (!go(0.86)) return cancelled();
    // To about the edge length asked for (a triangle of side L covers 0.433 L^2).
    double area = 0;
    for (int fi = 0; fi < out.m_F.Count(); ++fi) {
        const ON_MeshFace& F = out.m_F[fi];
        area += 0.5 * ON_CrossProduct(out.Vertex(F.vi[1]) - out.Vertex(F.vi[0]), out.Vertex(F.vi[2]) - out.Vertex(F.vi[0])).Length();
    }
    const int want = std::max(8, int(area / (0.433 * L * L)));
    if (out.m_F.Count() > want) {
        ReduceSettings rs;
        rs.target = want;
        rs.keepBoundary = true;
        rs.keepCreases = false;
        ON_Mesh r = reduceMesh(out, rs);
        if (r.m_F.Count() > 0) out = std::move(r);
    }
    if (!go(0.97)) return cancelled();
    weldMesh(out, 180, 1e-9 * diag);
    out.DestroyTopology();
    rebuildMeshNormals(out);
    go(1);
    return out;
}

}  // namespace dn
