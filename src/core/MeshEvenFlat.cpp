// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/MeshEvenFlat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include "core/FlatMeshRefine.h"

namespace dn {

namespace {

double minAngleOf(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c)
{
    auto ang = [](const ON_2dPoint& p, const ON_2dPoint& q, const ON_2dPoint& r) {
        const ON_2dVector u = q - p, v = r - p;
        const double lu = u.Length(), lv = v.Length();
        if (lu <= 0 || lv <= 0) return 0.0;
        return std::acos(std::clamp((u * v) / (lu * lv), -1.0, 1.0)) * 180 / ON_PI;
    };
    return std::min({ang(a, b, c), ang(b, c, a), ang(c, a, b)});
}

}  // namespace

EvenFlatResult evenFlatRegions(ON_Mesh& m, double minAngle, const std::vector<const ON_Mesh*>& before)
{
    EvenFlatResult res;
    if (m.FaceCount() < 6) return res;
    // Points by place, triangles on them.
    const bool dbl = m.HasDoublePrecisionVertices();
    std::vector<ON_3dPoint> P;
    std::map<std::array<double, 3>, int> place;
    std::vector<int> pid(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) {
        const ON_3dPoint p = dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
        auto [it, fresh] = place.emplace(std::array<double, 3>{p.x, p.y, p.z}, int(P.size()));
        if (fresh) P.push_back(p);
        pid[size_t(i)] = it->second;
    }
    // T: by place (to find the regions); TV: the mesh's own vertices (kept, so creases keep their own normals).
    std::vector<std::array<int, 3>> T, TV;
    for (int fi = 0; fi < m.FaceCount(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        const int a = pid[size_t(f.vi[0])], b = pid[size_t(f.vi[1])], c = pid[size_t(f.vi[2])], d = pid[size_t(f.vi[3])];
        T.push_back({a, b, c});
        TV.push_back({f.vi[0], f.vi[1], f.vi[2]});
        if (f.IsQuad()) T.push_back({a, c, d}), TV.push_back({f.vi[0], f.vi[2], f.vi[3]});
    }
    // Points the inputs had already (`before`): a region made of these alone was not cut this time.
    std::vector<char> fresh(P.size(), before.empty() ? 1 : 0);
    if (!before.empty()) {
        std::set<std::array<double, 3>> had;
        for (const ON_Mesh* b : before) {
            if (!b) continue;
            const bool bd = b->HasDoublePrecisionVertices();
            for (int i = 0; i < b->VertexCount(); ++i) {
                const ON_3dPoint p = bd ? b->m_dV[i] : ON_3dPoint(b->m_V[i]);
                had.insert({p.x, p.y, p.z});
            }
        }
        bool any = false;
        for (const auto& [at, id] : place)
            if (!had.count(at)) fresh[size_t(id)] = 1, any = true;
        if (!any) return res;
    }
    // How many triangles of the whole mesh use each point (counted once, not once a region).
    std::vector<int> usesAll(P.size(), 0);
    for (const auto& tr : T)
        for (int v : tr) ++usesAll[size_t(v)];
    ON_BoundingBox bb;
    for (const auto& p : P) bb.Set(p, bb.IsValid());
    const double size = std::max(bb.Diagonal().Length(), 1e-12);
    const double planeTol = 1e-9 * size;
    std::vector<ON_3dVector> N(T.size());
    for (size_t t = 0; t < T.size(); ++t) {
        N[t] = ON_CrossProduct(P[size_t(T[t][1])] - P[size_t(T[t][0])], P[size_t(T[t][2])] - P[size_t(T[t][0])]);
        if (!N[t].Unitize()) N[t] = ON_3dVector::ZeroVector;
    }
    auto ekey = [](int a, int b) { return (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b)); };
    std::unordered_map<std::uint64_t, std::vector<int>> edgeTris;
    for (size_t t = 0; t < T.size(); ++t)
        for (int k = 0; k < 3; ++k) edgeTris[ekey(T[t][size_t(k)], T[t][size_t((k + 1) % 3)])].push_back(int(t));
    std::vector<int> region(T.size(), -1);
    std::vector<std::array<int, 3>> outT;
    std::vector<ON_3dPoint> outP;
    std::vector<ON_3dVector> outN;
    const bool normals = m.HasVertexNormals();
    for (int i = 0; i < m.VertexCount(); ++i) {
        outP.push_back(dbl ? m.m_dV[i] : ON_3dPoint(m.m_V[i]));
        if (normals) outN.push_back(ON_3dVector(m.m_N[i]));
    }
    bool changed = false;
    for (size_t seed = 0; seed < T.size(); ++seed) {
        if (region[seed] >= 0) continue;
        region[seed] = int(seed);
        std::vector<int> tris{int(seed)};
        if (N[seed].IsZero()) {
            outT.push_back(TV[seed]);
            continue;
        }
        const ON_3dVector n = N[seed];
        const ON_3dPoint o = P[size_t(T[seed][0])];
        for (size_t q = 0; q < tris.size(); ++q) {
            const auto& tr = T[size_t(tris[q])];
            for (int k = 0; k < 3; ++k) {
                const auto& near = edgeTris[ekey(tr[size_t(k)], tr[size_t((k + 1) % 3)])];
                if (near.size() != 2) continue;  // an open or non-manifold edge: the region stops there
                for (int u : near) {
                    if (region[size_t(u)] >= 0 || N[size_t(u)] * n < 1 - 1e-10) continue;
                    bool inPlane = true;
                    for (int v : T[size_t(u)]) inPlane = inPlane && std::abs((P[size_t(v)] - o) * n) <= planeTol;
                    if (!inPlane) continue;
                    region[size_t(u)] = int(seed);
                    tris.push_back(u);
                }
            }
        }
        auto keep = [&] {
            for (int t : tris) outT.push_back(TV[size_t(t)]);
        };
        if (tris.size() < 6) {
            keep();
            continue;
        }
        if (!before.empty()) {
            bool cut = false;
            for (int t : tris)
                for (int v : T[size_t(t)]) cut = cut || fresh[size_t(v)];
            if (!cut) {
                keep();
                continue;
            }
        }
        // In the plane's own lengths.
        ON_Plane pl(o, n);
        std::vector<ON_2dPoint> Q;
        std::unordered_map<int, int> local;  // place -> local point
        std::vector<int> rep, repV;           // local point -> place, and the mesh's vertex used for it
        std::vector<std::array<int, 3>> LT;
        for (int t : tris) {
            std::array<int, 3> l{};
            for (int k = 0; k < 3; ++k) {
                const int v = T[size_t(t)][size_t(k)];
                auto [it, fresh] = local.emplace(v, int(rep.size()));
                if (fresh) {
                    rep.push_back(v);
                    repV.push_back(TV[size_t(t)][size_t(k)]);
                    const ON_3dVector d = P[size_t(v)] - pl.origin;
                    Q.push_back(ON_2dPoint(d * pl.xaxis, d * pl.yaxis));
                }
                l[size_t(k)] = it->second;
            }
            LT.push_back(l);
        }
        double worst = 180;
        for (const auto& l : LT) worst = std::min(worst, minAngleOf(Q[size_t(l[0])], Q[size_t(l[1])], Q[size_t(l[2])]));
        if (worst >= minAngle) {
            keep();
            continue;
        }
        // Its outline: sides used once (each side used at most once each way, else left as it is).
        std::map<std::pair<int, int>, int> dir;
        for (const auto& l : LT)
            for (int k = 0; k < 3; ++k) ++dir[{l[size_t(k)], l[size_t((k + 1) % 3)]}];
        std::set<std::pair<int, int>> fixed;
        bool ok = true;
        for (const auto& [e, c] : dir) {
            if (c > 1) ok = false;
            if (!dir.count({e.second, e.first})) fixed.insert({std::min(e.first, e.second), std::max(e.first, e.second)});
        }
        // Turned-over triangles: left as it is.
        for (const auto& l : LT) {
            const ON_2dPoint &A = Q[size_t(l[0])], &B = Q[size_t(l[1])], &C = Q[size_t(l[2])];
            const double cr = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
            if (cr < -1e-12 * size * size) ok = false;
        }
        // An inner point used by a triangle outside the region (touching it at a point) has to stay.
        const size_t nOld = Q.size();
        std::vector<char> onOutline(nOld, 0);
        for (const auto& [a, b] : fixed) onOutline[size_t(a)] = onOutline[size_t(b)] = 1;
        if (ok) {
            std::vector<int> usesIn(nOld, 0);
            for (const auto& l : LT)
                for (int v : l) ++usesIn[size_t(v)];
            for (size_t k = 0; k < nOld && ok; ++k)
                if (!onOutline[k] && usesIn[k] != usesAll[size_t(rep[k])]) ok = false;
        }
        if (!ok || fixed.empty()) {
            keep();
            continue;
        }
        // Sizes: next to the outline its own spacing, growing by 0.3 of the distance away from it.
        std::vector<std::pair<ON_2dPoint, ON_2dPoint>> sides;
        double smallest = ON_DBL_MAX, largest = 0;
        for (const auto& [a, b] : fixed) {
            sides.push_back({Q[size_t(a)], Q[size_t(b)]});
            const double l = Q[size_t(a)].DistanceTo(Q[size_t(b)]);
            smallest = std::min(smallest, l), largest = std::max(largest, l);
        }
        smallest = std::max(smallest, 1e-6 * size);
        auto sizeAt = [&](const ON_2dPoint& p) {
            double best = ON_DBL_MAX;
            for (const auto& [a, b] : sides) {
                const ON_2dVector ab = b - a;
                const double l2 = ab * ab;
                const double t = l2 > 0 ? std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : 0.0;
                const double d = p.DistanceTo(a + t * ab);
                best = std::min(best, std::sqrt(l2) + 0.3 * d);
            }
            return std::min(std::max(best, smallest), largest);
        };
        std::vector<std::array<int, 3>> LT2 = LT;
        std::vector<ON_2dPoint> Q2 = Q;
        refineGraded(Q2, LT2, fixed, sizeAt, smallest, 20 * tris.size() + 200, 28);
        // Not better: kept as it was.
        double worst2 = 180;
        for (const auto& l : LT2) worst2 = std::min(worst2, minAngleOf(Q2[size_t(l[0])], Q2[size_t(l[1])], Q2[size_t(l[2])]));
        if (!(worst2 > worst)) {
            keep();
            continue;
        }
        std::vector<int> to(Q2.size());
        for (size_t k = 0; k < Q2.size(); ++k) {
            if (k < nOld && onOutline[k]) {
                to[k] = repV[k];
                continue;
            }
            to[k] = int(outP.size());
            outP.push_back(pl.origin + Q2[k].x * pl.xaxis + Q2[k].y * pl.yaxis);
            if (normals) outN.push_back(n);
        }
        for (const auto& l : LT2) outT.push_back({to[size_t(l[0])], to[size_t(l[1])], to[size_t(l[2])]});
        ++res.regions;
        res.before += int(tris.size());
        res.after += int(LT2.size());
        changed = true;
    }
    if (!changed) return res;
    ON_Mesh out(int(outT.size()), int(outP.size()), normals, false);
    for (size_t i = 0; i < outP.size(); ++i) {
        out.SetVertex(int(i), outP[i]);
        if (normals) out.SetVertexNormal(int(i), outN[i]);
    }
    for (const auto& t : outT) out.SetTriangle(out.FaceCount(), t[0], t[1], t[2]);
    out.CullUnusedVertices();
    out.ComputeFaceNormals();
    if (!normals) out.ComputeVertexNormals();
    m = std::move(out);
    return res;
}

}  // namespace dn
