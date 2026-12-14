// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "PointCloudTools.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace dn {

namespace {

struct CellKey {
    long long x, y, z;
    bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct CellHash {
    size_t operator()(const CellKey& k) const
    {
        return size_t(k.x * 73856093LL) ^ size_t(k.y * 19349663LL) ^ size_t(k.z * 83492791LL);
    }
};

CellKey cellOf(const ON_3dPoint& p, const ON_3dPoint& origin, double h)
{
    return {(long long)std::floor((p.x - origin.x) / h), (long long)std::floor((p.y - origin.y) / h), (long long)std::floor((p.z - origin.z) / h)};
}

ON_PointCloud keepIndices(const ON_PointCloud& c, std::vector<int> keep)
{
    std::sort(keep.begin(), keep.end());
    ON_PointCloud out;
    const bool colours = c.HasPointColors();
    out.m_P.Reserve(int(keep.size()));
    for (int i : keep) {
        out.m_P.Append(c.m_P[i]);
        if (colours) out.m_C.Append(c.m_C[i]);
    }
    return out;
}

// The point nearest the middle of each occupied cube of side h.
std::vector<int> perCube(const ON_PointCloud& c, double h, const ON_3dPoint& origin)
{
    std::unordered_map<CellKey, std::pair<int, double>, CellHash> best;
    best.reserve(size_t(c.m_P.Count()));
    for (int i = 0; i < c.m_P.Count(); ++i) {
        const ON_3dPoint& p = c.m_P[i];
        const CellKey k = cellOf(p, origin, h);
        const ON_3dPoint mid(origin.x + (double(k.x) + 0.5) * h, origin.y + (double(k.y) + 0.5) * h, origin.z + (double(k.z) + 0.5) * h);
        const double d = p.DistanceTo(mid);
        auto [it, added] = best.try_emplace(k, i, d);
        if (!added && d < it->second.second) it->second = {i, d};
    }
    std::vector<int> out;
    out.reserve(best.size());
    for (const auto& [k, v] : best) out.push_back(v.first);
    return out;
}

}  // namespace

ON_PointCloud mergePoints(const std::vector<const ON_Geometry*>& pieces)
{
    ON_PointCloud out;
    bool colours = !pieces.empty();
    for (const ON_Geometry* g : pieces) {
        const auto* c = ON_PointCloud::Cast(g);
        colours = colours && c && c->HasPointColors();
    }
    for (const ON_Geometry* g : pieces) {
        if (const auto* p = ON_Point::Cast(g)) out.m_P.Append(p->point);
        else if (const auto* c = ON_PointCloud::Cast(g))
            for (int i = 0; i < c->m_P.Count(); ++i) {
                out.m_P.Append(c->m_P[i]);
                if (colours) out.m_C.Append(c->m_C[i]);
            }
    }
    return out;
}

ON_PointCloud addPoints(const ON_PointCloud& target, const std::vector<std::pair<const ON_Geometry*, ON_Color>>& added)
{
    ON_PointCloud out(target);
    out.DestroyHiddenPointArray();
    const bool colours = target.HasPointColors(), normals = target.HasPointNormals(), values = target.HasPointValues();
    for (const auto& [g, colour] : added) {
        if (const auto* p = ON_Point::Cast(g)) {
            out.m_P.Append(p->point);
            if (colours) out.m_C.Append(colour);
            if (normals) out.m_N.Append(ON_3dVector::ZeroVector);
            if (values) out.m_V.Append(0.0);
        } else if (const auto* c = ON_PointCloud::Cast(g)) {
            for (int i = 0; i < c->m_P.Count(); ++i) {
                out.m_P.Append(c->m_P[i]);
                if (colours) out.m_C.Append(c->HasPointColors() ? c->m_C[i] : colour);
                if (normals) out.m_N.Append(c->HasPointNormals() ? c->m_N[i] : ON_3dVector::ZeroVector);
                if (values) out.m_V.Append(c->HasPointValues() ? c->m_V[i] : 0.0);
            }
        }
    }
    out.InvalidateBoundingBox();
    return out;
}

ON_PointCloud withoutPoints(const ON_PointCloud& c, const std::vector<int>& drop)
{
    std::vector<char> gone(size_t(c.m_P.Count()), 0);
    for (int i : drop)
        if (i >= 0 && i < c.m_P.Count()) gone[size_t(i)] = 1;
    ON_PointCloud out(c);
    out.m_P.SetCount(0), out.m_C.SetCount(0), out.m_N.SetCount(0), out.m_V.SetCount(0);
    out.DestroyHiddenPointArray();
    for (int i = 0; i < c.m_P.Count(); ++i) {
        if (gone[size_t(i)]) continue;
        out.m_P.Append(c.m_P[i]);
        if (c.HasPointColors()) out.m_C.Append(c.m_C[i]);
        if (c.HasPointNormals()) out.m_N.Append(c.m_N[i]);
        if (c.HasPointValues()) out.m_V.Append(c.m_V[i]);
    }
    out.InvalidateBoundingBox();
    return out;
}

ON_PointCloud reduceToFraction(const ON_PointCloud& c, double fraction)
{
    const int n = c.m_P.Count();
    const int target = std::clamp(int(std::lround(n * fraction)), 1, std::max(n, 1));
    if (n == 0 || target >= n) return c;
    const ON_BoundingBox box = c.BoundingBox();
    const ON_3dPoint origin = box.m_min;
    // The cube size giving the count nearest the target, by halving the range between too small and too big.
    double lo = 0, hi = std::max(box.Diagonal().Length(), 1e-12) * 1.01;  // hi: everything in one cube
    std::vector<int> best;
    for (int it = 0; it < 32; ++it) {
        const double h = lo > 0 ? std::sqrt(lo * hi) : hi / 1024;
        const std::vector<int> kept = perCube(c, h, origin);
        if (best.empty() || std::abs(int(kept.size()) - target) < std::abs(int(best.size()) - target)) best = kept;
        if (int(kept.size()) > target) lo = h;
        else hi = h;
        if (std::abs(int(kept.size()) - target) <= target / 200 || hi / std::max(lo, 1e-300) < 1.0001) break;
    }
    return keepIndices(c, best);
}

ON_PointCloud reduceToSpacing(const ON_PointCloud& c, double spacing)
{
    if (!(spacing > 0) || c.m_P.Count() == 0) return c;
    const ON_3dPoint origin = c.BoundingBox().m_min;
    std::unordered_map<CellKey, std::vector<int>, CellHash> kept;  // per cube of side `spacing`
    std::vector<int> keep;
    for (int i = 0; i < c.m_P.Count(); ++i) {
        const ON_3dPoint& p = c.m_P[i];
        const CellKey k = cellOf(p, origin, spacing);
        bool near = false;
        for (long long dx = -1; dx <= 1 && !near; ++dx)
            for (long long dy = -1; dy <= 1 && !near; ++dy)
                for (long long dz = -1; dz <= 1 && !near; ++dz) {
                    const auto it = kept.find({k.x + dx, k.y + dy, k.z + dz});
                    if (it == kept.end()) continue;
                    for (int j : it->second)
                        if (c.m_P[j].DistanceTo(p) < spacing) {
                            near = true;
                            break;
                        }
                }
        if (near) continue;
        kept[k].push_back(i);
        keep.push_back(i);
    }
    return keepIndices(c, keep);
}

}  // namespace dn
