// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshReduce.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <queue>
#include <string>
#include <unordered_map>

#include "core/MeshWeld.h"

namespace dn {

namespace {

std::uint64_t key(int a, int b)
{
    if (a > b) std::swap(a, b);
    return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}

ON_3dPoint vtx(const ON_Mesh& m, int i) { return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]); }

// A quadric: the sum of squared distances to planes, as the symmetric 4 x 4 matrix's ten numbers.
struct Quadric {
    double q[10] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};  // aa ab ac ad bb bc bd cc cd dd
    void addPlane(const ON_3dVector& n, double d, double w)
    {
        const double a = n.x, b = n.y, c = n.z;
        q[0] += w * a * a, q[1] += w * a * b, q[2] += w * a * c, q[3] += w * a * d;
        q[4] += w * b * b, q[5] += w * b * c, q[6] += w * b * d;
        q[7] += w * c * c, q[8] += w * c * d, q[9] += w * d * d;
    }
    Quadric& operator+=(const Quadric& o)
    {
        for (int i = 0; i < 10; ++i) q[i] += o.q[i];
        return *this;
    }
    double at(const ON_3dPoint& p) const
    {
        const double x = p.x, y = p.y, z = p.z;
        return q[0] * x * x + 2 * q[1] * x * y + 2 * q[2] * x * z + 2 * q[3] * x + q[4] * y * y + 2 * q[5] * y * z + 2 * q[6] * y +
               q[7] * z * z + 2 * q[8] * z + q[9];
    }
    // The point where it is least, if the matrix can be solved.
    bool best(ON_3dPoint& p) const
    {
        const double a = q[0], b = q[1], c = q[2], d = q[4], e = q[5], f = q[7];
        const double det = a * (d * f - e * e) - b * (b * f - c * e) + c * (b * e - c * d);
        const double scale = std::abs(a) + std::abs(d) + std::abs(f);
        if (!(std::abs(det) > 1e-12 * scale * scale * scale) || scale == 0) return false;
        const double r0 = -q[3], r1 = -q[6], r2 = -q[8];
        p.x = (r0 * (d * f - e * e) - b * (r1 * f - e * r2) + c * (r1 * e - d * r2)) / det;
        p.y = (a * (r1 * f - e * r2) - r0 * (b * f - c * e) + c * (b * r2 - r1 * c)) / det;
        p.z = (a * (d * r2 - r1 * e) - b * (b * r2 - r1 * c) + r0 * (b * e - c * d)) / det;
        return p.IsValid();
    }
};

struct Welded {
    std::vector<ON_3dPoint> p;
    std::vector<std::array<int, 3>> t;
};

// Triangles over points at one place joined (quads cut along their shorter diagonal); faces without area left out.
Welded weldedTriangles(const ON_Mesh& m)
{
    Welded w;
    const ON_MeshTopology& top = m.Topology();
    w.p.resize(size_t(top.m_topv.Count()));
    for (int i = 0; i < top.m_topv.Count(); ++i) w.p[size_t(i)] = top.TopVertexPoint(i);
    auto add = [&](int a, int b, int c) {
        a = top.m_topv_map[a], b = top.m_topv_map[b], c = top.m_topv_map[c];
        if (a == b || b == c || a == c) return;
        w.t.push_back({a, b, c});
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        if (F.IsQuad()) {
            const double d02 = vtx(m, F.vi[0]).DistanceTo(vtx(m, F.vi[2])), d13 = vtx(m, F.vi[1]).DistanceTo(vtx(m, F.vi[3]));
            if (d02 <= d13) add(F.vi[0], F.vi[1], F.vi[2]), add(F.vi[0], F.vi[2], F.vi[3]);
            else add(F.vi[0], F.vi[1], F.vi[3]), add(F.vi[1], F.vi[2], F.vi[3]);
        } else add(F.vi[0], F.vi[1], F.vi[2]);
    }
    return w;
}

ON_3dVector triNormal(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) { return ON_CrossProduct(b - a, c - a); }

}  // namespace

ON_Mesh reduceMesh(const ON_Mesh& mesh, const ReduceSettings& s)
{
    Welded w = weldedTriangles(mesh);
    const size_t nv = w.p.size(), nt = w.t.size();
    std::vector<ON_3dPoint>& P = w.p;
    std::vector<std::array<int, 3>>& T = w.t;
    std::vector<char> faceAlive(nt, 1);
    std::vector<std::vector<int>> vf(nv);
    for (size_t f = 0; f < nt; ++f)
        for (int v : T[f]) vf[size_t(v)].push_back(int(f));
    // Edges: how many faces use each, and the faces' normals across it.
    struct EdgeUse {
        int count = 0, f0 = -1, f1 = -1;
    };
    std::unordered_map<std::uint64_t, EdgeUse> edges;
    edges.reserve(nt * 2);
    for (size_t f = 0; f < nt; ++f)
        for (int k = 0; k < 3; ++k) {
            EdgeUse& e = edges[key(T[f][size_t(k)], T[f][size_t((k + 1) % 3)])];
            if (e.count == 0) e.f0 = int(f);
            else if (e.count == 1) e.f1 = int(f);
            ++e.count;
        }
    std::vector<Quadric> Q(nv);
    std::vector<ON_3dVector> fn(nt);
    for (size_t f = 0; f < nt; ++f) {
        ON_3dVector n = triNormal(P[size_t(T[f][0])], P[size_t(T[f][1])], P[size_t(T[f][2])]);
        const double area = 0.5 * n.Length();
        if (!n.Unitize()) continue;
        fn[f] = n;
        const double d = -(n * ON_3dVector(P[size_t(T[f][0])]));
        for (int v : T[f]) Q[size_t(v)].addPlane(n, d, area);
    }
    // Kept points: on open edges and sharp edges (as asked), and always where more than two faces meet at an edge.
    std::vector<char> locked(nv, 0);
    const double creaseCos = std::cos(s.creaseAngle * ON_PI / 180.0);
    for (const auto& [k, e] : edges) {
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        bool lock = e.count > 2;
        if (e.count == 1) {
            lock = lock || s.keepBoundary;
            // Not kept: planes standing on the open edge keep the outline from wandering.
            const ON_3dPoint pa = P[size_t(a)], pb = P[size_t(b)];
            ON_3dVector side = ON_CrossProduct(pb - pa, fn[size_t(e.f0)]);
            if (side.Unitize()) {
                const double wgt = (pb - pa).LengthSquared() * 10;
                Q[size_t(a)].addPlane(side, -(side * ON_3dVector(pa)), wgt);
                Q[size_t(b)].addPlane(side, -(side * ON_3dVector(pa)), wgt);
            }
        }
        if (e.count == 2 && s.keepCreases && fn[size_t(e.f0)] * fn[size_t(e.f1)] < creaseCos) lock = true;
        if (lock) locked[size_t(a)] = locked[size_t(b)] = 1;
    }
    std::vector<unsigned> stamp(nv, 0);
    std::vector<char> vAlive(nv, 1);
    struct Cand {
        double cost;
        int u, v;
        unsigned su, sv;
        ON_3dPoint at;
        bool operator<(const Cand& o) const { return cost > o.cost; }
    };
    std::priority_queue<Cand> heap;
    auto consider = [&](int u, int v) {
        if (locked[size_t(u)] && locked[size_t(v)]) return;
        Quadric q = Q[size_t(u)];
        q += Q[size_t(v)];
        ON_3dPoint at;
        if (locked[size_t(u)]) at = P[size_t(u)];
        else if (locked[size_t(v)]) at = P[size_t(v)];
        else if (!q.best(at) || at.DistanceTo(P[size_t(u)]) > 2 * P[size_t(u)].DistanceTo(P[size_t(v)]) + 1e-12) {
            // No single best point (flat around the edge): the best of its ends and its middle.
            const ON_3dPoint m = 0.5 * (P[size_t(u)] + P[size_t(v)]);
            at = m;
            double c = q.at(m);
            for (const ON_3dPoint& p : {P[size_t(u)], P[size_t(v)]})
                if (q.at(p) < c) c = q.at(p), at = p;
        }
        // Ties broken toward short edges, so flat regions thin out evenly.
        const double cost = std::max(0.0, q.at(at)) + 1e-12 * P[size_t(u)].DistanceToSquared(P[size_t(v)]);
        heap.push({cost, u, v, stamp[size_t(u)], stamp[size_t(v)], at});
    };
    for (const auto& [k, e] : edges) consider(int(k >> 32), int(k & 0xffffffffu));
    long alive = long(nt);
    std::vector<int> mark(nv, -1);
    int markRound = 0;
    auto neighbours = [&](int v, std::vector<int>& out) {
        out.clear();
        ++markRound;
        for (int f : vf[size_t(v)]) {
            if (!faceAlive[size_t(f)]) continue;
            for (int x : T[size_t(f)])
                if (x != v && mark[size_t(x)] != markRound) {
                    mark[size_t(x)] = markRound;
                    out.push_back(x);
                }
        }
    };
    std::vector<int> nu, nvv;
    while (alive > s.target && !heap.empty()) {
        const Cand c = heap.top();
        heap.pop();
        if (!vAlive[size_t(c.u)] || !vAlive[size_t(c.v)] || stamp[size_t(c.u)] != c.su || stamp[size_t(c.v)] != c.sv) continue;
        // The cheapest collapse left changes the shape more than allowed: the rest would too.
        if (s.maxError > 0 && c.cost > s.maxError * s.maxError) break;
        // Keep the locked end (if any); the other goes.
        const int keep = locked[size_t(c.v)] ? c.v : c.u, gone = keep == c.u ? c.v : c.u;
        // The edge must still be there, with one or two faces (two faces: exactly two points shared round it).
        neighbours(c.u, nu);
        neighbours(c.v, nvv);
        if (std::find(nu.begin(), nu.end(), c.v) == nu.end()) continue;
        int edgeFaces = 0;
        for (int f : vf[size_t(c.u)])
            if (faceAlive[size_t(f)]) {
                const auto& t = T[size_t(f)];
                if (t[0] == c.v || t[1] == c.v || t[2] == c.v) ++edgeFaces;
            }
        int shared = 0;
        ++markRound;
        for (int x : nu) mark[size_t(x)] = markRound;
        for (int x : nvv)
            if (mark[size_t(x)] == markRound) ++shared;
        if (shared != edgeFaces || edgeFaces == 0) continue;
        // No face turned over (or squeezed flat) by the move.
        bool ok = true;
        for (int end : {c.u, c.v}) {
            for (int f : vf[size_t(end)]) {
                if (!faceAlive[size_t(f)]) continue;
                const auto& t = T[size_t(f)];
                if ((t[0] == c.u || t[1] == c.u || t[2] == c.u) && (t[0] == c.v || t[1] == c.v || t[2] == c.v)) continue;
                std::array<ON_3dPoint, 3> q = {P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]};
                for (int k = 0; k < 3; ++k)
                    if (t[size_t(k)] == end) q[size_t(k)] = c.at;
                ON_3dVector before = triNormal(P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]), after = triNormal(q[0], q[1], q[2]);
                const double lb = before.Length(), la = after.Length();
                if (la <= 1e-14 * (lb + 1) || before * after < 0.2 * lb * la) {
                    ok = false;
                    break;
                }
                // Card 77L: nor three points in a line (along a straight sharp edge, whose points all stay): a face with
                // no height has no sure normal, and drew as broken bits of sharp edge. Height over longest side.
                auto flatness = [](const std::array<ON_3dPoint, 3>& p, double twice) {
                    const double l2 = std::max({p[0].DistanceToSquared(p[1]), p[1].DistanceToSquared(p[2]), p[2].DistanceToSquared(p[0])});
                    return l2 > 0 ? twice / l2 : 0.0;
                };
                const double flat = flatness(q, la);
                if (s.noFlatFaces && flat < 1e-3 && flat < flatness({P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]}, lb)) {
                    ok = false;
                    break;
                }
            }
            if (!ok) break;
        }
        if (!ok) continue;
        // Collapse.
        for (int f : vf[size_t(gone)]) {
            if (!faceAlive[size_t(f)]) continue;
            auto& t = T[size_t(f)];
            if (t[0] == keep || t[1] == keep || t[2] == keep) {
                faceAlive[size_t(f)] = 0;
                --alive;
                continue;
            }
            for (int& x : t)
                if (x == gone) x = keep;
            vf[size_t(keep)].push_back(f);
        }
        vAlive[size_t(gone)] = 0;
        vf[size_t(gone)].clear();
        P[size_t(keep)] = c.at;
        Q[size_t(keep)] += Q[size_t(gone)];
        ++stamp[size_t(keep)];
        // Drop dead faces from its list now and then.
        auto& list = vf[size_t(keep)];
        list.erase(std::remove_if(list.begin(), list.end(), [&](int f) { return !faceAlive[size_t(f)]; }), list.end());
        neighbours(keep, nu);
        for (int x : nu) consider(keep, x);
    }
    // The result: live faces over the points still used.
    ON_Mesh out;
    std::vector<int> index(nv, -1);
    int fi = 0;
    for (size_t f = 0; f < nt; ++f) {
        if (!faceAlive[f]) continue;
        int ix[3];
        for (int k = 0; k < 3; ++k) {
            int& i = index[size_t(T[f][size_t(k)])];
            if (i < 0) {
                i = out.m_V.Count();
                out.SetVertex(i, P[size_t(T[f][size_t(k)])]);
            }
            ix[k] = i;
        }
        out.SetTriangle(fi++, ix[0], ix[1], ix[2]);
    }
    out.ComputeFaceNormals();
    out.ComputeVertexNormals();
    if (s.keepCreases) unweldMesh(out, s.creaseAngle, true);
    return out;
}

int quadrangulateMesh(ON_Mesh& mesh, double angle, double ratio)
{
    const int nf = mesh.m_F.Count();
    if (!mesh.HasFaceNormals()) mesh.ComputeFaceNormals();
    std::unordered_map<std::uint64_t, std::vector<int>> byEdge;
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        if (!F.IsTriangle()) continue;
        for (int k = 0; k < 3; ++k) byEdge[key(F.vi[k], F.vi[(k + 1) % 3])].push_back(f);
    }
    const double cosLimit = std::cos(angle * ON_PI / 180.0);
    struct Pair {
        double score;
        int f, g;
        std::array<int, 4> quad;
    };
    std::vector<Pair> pairs;
    for (const auto& [k, fs] : byEdge) {
        if (fs.size() != 2) continue;
        const int f = fs[0], g = fs[1];
        const ON_MeshFace &F = mesh.m_F[f], &G = mesh.m_F[g];
        // f's shared edge (a, b) in its order; g has it as (b, a).
        int i = -1;
        for (int c = 0; c < 3; ++c)
            if (key(F.vi[c], F.vi[(c + 1) % 3]) == k) i = c;
        if (i < 0) continue;
        const int a = F.vi[i], b = F.vi[(i + 1) % 3], c = F.vi[(i + 2) % 3];
        int d = -1;
        bool turned = false;
        for (int j = 0; j < 3; ++j) {
            if (G.vi[j] == b && G.vi[(j + 1) % 3] == a) d = G.vi[(j + 2) % 3];
            if (G.vi[j] == a && G.vi[(j + 1) % 3] == b) turned = true;
        }
        if (d < 0 || turned || d == c) continue;
        ON_3dVector n0 = mesh.m_FN[f], n1 = mesh.m_FN[g];
        if (!n0.Unitize() || !n1.Unitize() || n0 * n1 < cosLimit) continue;
        const std::array<int, 4> q = {a, d, b, c};
        std::array<ON_3dPoint, 4> p;
        for (int j = 0; j < 4; ++j) p[size_t(j)] = vtx(mesh, q[size_t(j)]);
        // Convex: every corner turns the same way about the pair's normal.
        const ON_3dVector n = n0 + n1;
        bool convex = true;
        double score = 0, lo = 1e300, hi = 0;
        for (int j = 0; j < 4; ++j) {
            const ON_3dVector e0 = p[size_t((j + 1) % 4)] - p[size_t(j)], e1 = p[size_t((j + 3) % 4)] - p[size_t(j)];
            if (ON_CrossProduct(e0, e1) * n <= 0) convex = false;
            const double l = e0.Length();
            lo = std::min(lo, l), hi = std::max(hi, l);
            ON_3dVector u0 = e0, u1 = e1;
            if (u0.Unitize() && u1.Unitize()) score += std::abs(std::acos(std::clamp(u0 * u1, -1.0, 1.0)) - ON_PI / 2);
        }
        if (!convex || !(lo > 0) || hi / lo > ratio) continue;
        pairs.push_back({score + (1 - n0 * n1), f, g, q});
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.score < y.score; });
    std::vector<char> used(size_t(nf), 0);
    std::vector<char> drop(size_t(nf), 0);
    int made = 0;
    for (const Pair& pr : pairs) {
        if (used[size_t(pr.f)] || used[size_t(pr.g)]) continue;
        used[size_t(pr.f)] = used[size_t(pr.g)] = 1;
        ON_MeshFace& F = mesh.m_F[pr.f];
        for (int j = 0; j < 4; ++j) F.vi[j] = pr.quad[size_t(j)];
        drop[size_t(pr.g)] = 1;
        ++made;
    }
    if (!made) return 0;
    ON_SimpleArray<ON_MeshFace> faces;
    for (int f = 0; f < nf; ++f)
        if (!drop[size_t(f)]) faces.Append(mesh.m_F[f]);
    mesh.m_F = faces;
    mesh.m_FN.Destroy();
    mesh.ComputeFaceNormals();
    mesh.DestroyTopology();
    mesh.InvalidateBoundingBoxes();
    return made;
}

std::string rebuildMesh(ON_Mesh& mesh)
{
    std::vector<std::string> parts;
    if (mesh.m_T.Count() || mesh.m_TC.Count()) parts.push_back("texture coordinates");
    if (mesh.m_C.Count()) parts.push_back("colours");
    if (mesh.m_K.Count()) parts.push_back("curvatures");
    if (mesh.m_S.Count()) parts.push_back("surface parameters");
    mesh.m_T.Destroy();
    mesh.m_TC.Destroy();
    mesh.m_C.Destroy();
    mesh.m_K.Destroy();
    mesh.m_S.Destroy();
    mesh.m_Ttag = ON_MappingTag();
    const int before = mesh.VertexCount();
    mesh.CullUnusedVertices();
    const int unused = before - mesh.VertexCount();
    if (unused > 0) parts.push_back(std::to_string(unused) + (unused == 1 ? " unused vertex" : " unused vertices"));
    mesh.m_N.Destroy();
    mesh.m_FN.Destroy();
    mesh.ComputeFaceNormals();
    mesh.ComputeVertexNormals();
    mesh.DestroyTopology();
    mesh.InvalidateBoundingBoxes();
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) out += (i ? (i + 1 == parts.size() ? " and " : ", ") : "") + parts[i];
    return out;
}

std::unique_ptr<ON_Brep> meshToNurb(const ON_Mesh& mesh)
{
    ON_Mesh m(mesh);
    m.CullDegenerateFaces();
    if (m.FaceCount() == 0) return nullptr;
    std::unique_ptr<ON_Brep> b(ON_BrepFromMesh(m.Topology(), true, nullptr));
    if (!b || b->m_F.Count() == 0) return nullptr;
    // Its edges lie exactly on the mesh's: no gaps to allow for.
    for (int e = 0; e < b->m_E.Count(); ++e) b->m_E[e].m_tolerance = 0;
    for (int v = 0; v < b->m_V.Count(); ++v) b->m_V[v].m_tolerance = 0;
    for (int t = 0; t < b->m_T.Count(); ++t) b->m_T[t].m_tolerance[0] = b->m_T[t].m_tolerance[1] = 0;
    if (!b->IsValid()) return nullptr;
    return b;
}

std::vector<int> meshPart(const ON_Mesh& mesh, int face)
{
    const int nf = mesh.m_F.Count();
    if (face < 0 || face >= nf) return {};
    std::unordered_map<std::uint64_t, std::vector<int>> byEdge;
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int c = F.IsQuad() ? 4 : 3;
        for (int k = 0; k < c; ++k) byEdge[key(F.vi[k], F.vi[(k + 1) % c])].push_back(f);
    }
    std::vector<char> seen(size_t(nf), 0);
    std::vector<int> out{face}, todo{face};
    seen[size_t(face)] = 1;
    while (!todo.empty()) {
        const int f = todo.back();
        todo.pop_back();
        const ON_MeshFace& F = mesh.m_F[f];
        const int c = F.IsQuad() ? 4 : 3;
        for (int k = 0; k < c; ++k)
            for (int g : byEdge[key(F.vi[k], F.vi[(k + 1) % c])])
                if (!seen[size_t(g)]) {
                    seen[size_t(g)] = 1;
                    out.push_back(g);
                    todo.push_back(g);
                }
    }
    std::sort(out.begin(), out.end());
    return out;
}

namespace {
ON_Mesh facesOf(const ON_Mesh& mesh, const std::vector<char>& take)
{
    ON_Mesh out;
    std::vector<int> index(size_t(mesh.m_V.Count()), -1);
    const bool normals = mesh.HasVertexNormals();
    int fi = 0;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        if (!take[size_t(f)]) continue;
        const ON_MeshFace& F = mesh.m_F[f];
        int ix[4];
        for (int k = 0; k < 4; ++k) {
            int& i = index[size_t(F.vi[k])];
            if (i < 0) {
                i = out.m_V.Count();
                out.SetVertex(i, vtx(mesh, F.vi[k]));
                if (normals) out.SetVertexNormal(i, ON_3dVector(mesh.m_N[F.vi[k]]));
            }
            ix[k] = i;
        }
        if (F.IsQuad()) out.SetQuad(fi++, ix[0], ix[1], ix[2], ix[3]);
        else out.SetTriangle(fi++, ix[0], ix[1], ix[2]);
    }
    out.ComputeFaceNormals();
    if (!normals) out.ComputeVertexNormals();
    return out;
}
}  // namespace

ON_Mesh subMesh(const ON_Mesh& mesh, const std::vector<int>& faces)
{
    std::vector<char> take(size_t(mesh.m_F.Count()), 0);
    for (int f : faces)
        if (f >= 0 && f < mesh.m_F.Count()) take[size_t(f)] = 1;
    return facesOf(mesh, take);
}

ON_Mesh withoutFaces(const ON_Mesh& mesh, const std::vector<int>& faces)
{
    std::vector<char> take(size_t(mesh.m_F.Count()), 1);
    for (int f : faces)
        if (f >= 0 && f < mesh.m_F.Count()) take[size_t(f)] = 0;
    return facesOf(mesh, take);
}

std::vector<std::vector<ON_3dPoint>> meshEdges(const ON_Mesh& mesh, MeshEdgeKind kind, double creaseAngle)
{
    const ON_MeshTopology& top = mesh.Topology();
    ON_Mesh& m = const_cast<ON_Mesh&>(mesh);
    if (!m.HasFaceNormals()) m.ComputeFaceNormals();
    const double c = std::cos(creaseAngle * ON_PI / 180.0);
    std::vector<int> chosen;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        bool take = false;
        switch (kind) {
        case MeshEdgeKind::All: take = true; break;
        case MeshEdgeKind::Naked: take = E.m_topf_count == 1; break;
        case MeshEdgeKind::NonManifold: take = E.m_topf_count > 2; break;
        case MeshEdgeKind::Creases:
            if (E.m_topf_count == 2) {
                ON_3dVector a = mesh.m_FN[E.m_topfi[0]], b = mesh.m_FN[E.m_topfi[1]];
                take = a.Unitize() && b.Unitize() && a * b < c;
            }
            break;
        }
        if (take) chosen.push_back(e);
    }
    // Joined into runs through points where exactly two chosen edges meet.
    std::unordered_map<int, std::vector<int>> at;
    for (int e : chosen)
        for (int k = 0; k < 2; ++k) at[top.m_tope[e].m_topvi[k]].push_back(e);
    std::unordered_map<int, char> used;
    auto other = [&](int e, int v) { return top.m_tope[e].m_topvi[0] == v ? top.m_tope[e].m_topvi[1] : top.m_tope[e].m_topvi[0]; };
    std::vector<std::vector<ON_3dPoint>> out;
    auto walk = [&](int start, int e0) {
        std::vector<int> vs{start};
        int v = start, e = e0;
        while (true) {
            used[e] = 1;
            v = other(e, v);
            vs.push_back(v);
            if (v == start) break;
            const auto& list = at[v];
            if (list.size() != 2) break;
            const int next = list[0] == e ? list[1] : list[0];
            if (used.count(next)) break;
            e = next;
        }
        std::vector<ON_3dPoint> pts;
        for (int x : vs) pts.push_back(top.TopVertexPoint(x));
        out.push_back(std::move(pts));
    };
    // First from the ends and branch points, then the closed loops left.
    for (auto& [v, list] : at)
        if (list.size() != 2)
            for (int e : list)
                if (!used.count(e)) walk(v, e);
    for (int e : chosen)
        if (!used.count(e)) walk(top.m_tope[e].m_topvi[0], e);
    return out;
}

PolygonCount polygonCount(const ON_Mesh& mesh)
{
    PolygonCount c;
    c.vertices = mesh.VertexCount();
    for (int f = 0; f < mesh.m_F.Count(); ++f) (mesh.m_F[f].IsQuad() ? c.quads : c.triangles)++;
    return c;
}

namespace {

// One round: each face found has its shortest edge collapsed to the edge's middle (a point is in one collapse per
// round). The faces deleted.
int collapseRound(ON_Mesh& mesh, CollapseBy by, double limit)
{
    const ON_MeshTopology& top = mesh.Topology();
    const int ntv = top.m_topv.Count();
    std::vector<ON_3dPoint> P(static_cast<size_t>(ntv));
    for (int i = 0; i < ntv; ++i) P[size_t(i)] = top.TopVertexPoint(i);
    std::vector<int> partner(static_cast<size_t>(ntv), -1);
    const int nf = mesh.m_F.Count();
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int c = F.IsQuad() ? 4 : 3;
        std::vector<int> tv;
        for (int k = 0; k < c; ++k) tv.push_back(top.m_topv_map[F.vi[k]]);
        std::vector<ON_3dPoint> p;
        for (int v : tv) p.push_back(P[size_t(v)]);
        double area = 0.5 * ON_CrossProduct(p[1] - p[0], p[2] - p[0]).Length();
        if (c == 4) area += 0.5 * ON_CrossProduct(p[2] - p[0], p[3] - p[0]).Length();
        double lo = 1e300, hi = 0;
        int shortest = 0;
        for (int k = 0; k < c; ++k) {
            const double l = p[size_t(k)].DistanceTo(p[size_t((k + 1) % c)]);
            if (l < lo) lo = l, shortest = k;
            hi = std::max(hi, l);
        }
        bool hit = false;
        switch (by) {
        case CollapseBy::Area: hit = area < limit; break;
        case CollapseBy::EdgeLength: hit = lo < limit; break;
        case CollapseBy::AspectRatio: hit = lo > 0 ? hi / lo > limit : hi > 0; break;
        }
        if (!hit) continue;
        const int a = tv[size_t(shortest)], b = tv[size_t((shortest + 1) % c)];
        if (a == b || partner[size_t(a)] >= 0 || partner[size_t(b)] >= 0) continue;
        partner[size_t(a)] = b, partner[size_t(b)] = a;
    }
    bool any = false;
    for (int v = 0; v < ntv; ++v) any = any || partner[size_t(v)] >= 0;
    if (!any) return 0;
    // The pair's lower number stands for both, at their middle.
    auto rep = [&](int v) { return partner[size_t(v)] >= 0 ? std::min(v, partner[size_t(v)]) : v; };
    std::vector<int> topOf(static_cast<size_t>(mesh.m_V.Count()));
    for (int i = 0; i < mesh.m_V.Count(); ++i) topOf[size_t(i)] = rep(top.m_topv_map[i]);
    ON_SimpleArray<ON_MeshFace> faces;
    int dropped = 0;
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int c = F.IsQuad() ? 4 : 3;
        std::vector<int> corners;
        std::vector<int> groups;
        for (int k = 0; k < c; ++k) {
            const int g = topOf[size_t(F.vi[k])];
            if (std::find(groups.begin(), groups.end(), g) != groups.end()) continue;
            groups.push_back(g);
            corners.push_back(F.vi[k]);
        }
        if (corners.size() < 3) {
            ++dropped;
            continue;
        }
        ON_MeshFace G;
        G.vi[0] = corners[0], G.vi[1] = corners[1], G.vi[2] = corners[2], G.vi[3] = corners.size() == 4 ? corners[3] : corners[2];
        faces.Append(G);
    }
    for (int i = 0; i < mesh.m_V.Count(); ++i) {
        const int t = top.m_topv_map[i];
        if (partner[size_t(t)] >= 0) mesh.SetVertex(i, 0.5 * (P[size_t(t)] + P[size_t(partner[size_t(t)])]));
    }
    mesh.m_F = faces;
    mesh.DestroyTopology();
    return dropped;
}

}  // namespace

int collapseMeshFaces(ON_Mesh& mesh, CollapseBy by, double limit)
{
    // Rounds until nothing more is found: a small face loses an edge each round until it is gone.
    int dropped = 0;
    for (int round = 0; round < 64; ++round) {
        const int n = collapseRound(mesh, by, limit);
        if (!n) break;
        dropped += n;
    }
    if (!dropped) return 0;
    mesh.CullUnusedVertices();
    mesh.m_N.Destroy();
    mesh.m_FN.Destroy();
    mesh.ComputeFaceNormals();
    mesh.ComputeVertexNormals();
    mesh.DestroyTopology();
    mesh.InvalidateBoundingBoxes();
    return dropped;
}

}  // namespace dn
