// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshWeld.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <numeric>
#include <queue>
#include <utility>
#include <vector>

namespace dn {

namespace {

struct UnionFind {
    std::vector<int> parent;
    explicit UnionFind(int n) : parent(size_t(n)) { std::iota(parent.begin(), parent.end(), 0); }
    int find(int a)
    {
        while (parent[size_t(a)] != a) a = parent[size_t(a)] = parent[size_t(parent[size_t(a)])];
        return a;
    }
    void join(int a, int b)
    {
        a = find(a), b = find(b);
        if (a != b) parent[size_t(std::max(a, b))] = std::min(a, b);
    }
};

int cornerCount(const ON_MeshFace& f) { return f.IsQuad() ? 4 : 3; }

ON_3dVector faceNormal(const ON_Mesh& m, int fi)
{
    const ON_MeshFace& f = m.m_F[fi];
    const ON_3dPoint a = m.Vertex(f.vi[0]), b = m.Vertex(f.vi[1]), c = m.Vertex(f.vi[2]), d = m.Vertex(f.vi[3]);
    ON_3dVector n = ON_CrossProduct(c - a, d - b);  // for a triangle d == c: (c - a) x (c - b)
    n.Unitize();
    return n;
}

// The angle between two faces' normals, in degrees (0 when either has none).
double angleBetween(const ON_3dVector& a, const ON_3dVector& b)
{
    if (a.IsZero() || b.IsZero()) return 0;
    return std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI;
}

// For each vertex, the index of the first vertex at the same place (within `tol`).
std::vector<int> placeIds(const ON_Mesh& m, double tol)
{
    const int n = m.m_V.Count();
    std::vector<int> order(static_cast<size_t>(n));
    std::iota(order.begin(), order.end(), 0);
    std::vector<ON_3dPoint> p(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) p[size_t(i)] = m.Vertex(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return p[size_t(a)].x < p[size_t(b)].x; });
    UnionFind uf(n);
    for (size_t i = 0; i < order.size(); ++i)
        for (size_t j = i + 1; j < order.size() && p[size_t(order[j])].x - p[size_t(order[i])].x <= tol; ++j)
            if (p[size_t(order[i])].DistanceTo(p[size_t(order[j])]) <= tol) uf.join(order[i], order[j]);
    std::vector<int> id(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) id[size_t(i)] = uf.find(i);
    return id;
}

// One end of an edge as a face goes round: the face and the corner slots at the edge's two ends.
struct EdgeUse {
    int face, slotA, slotB;
    bool forward;  // the face goes from the key's first end to its second
};
using EdgeMap = std::map<std::pair<int, int>, std::vector<EdgeUse>>;

// Edges keyed by the ids of their ends (`key[v]` for vertex v).
EdgeMap edgesBy(const ON_Mesh& m, const std::vector<int>& key)
{
    EdgeMap edges;
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        const int k = cornerCount(f);
        for (int s = 0; s < k; ++s) {
            const int t = (s + 1) % k;
            const int a = key[size_t(f.vi[s])], b = key[size_t(f.vi[t])];
            if (a == b) continue;
            if (a < b) edges[{a, b}].push_back({fi, s, t, true});
            else edges[{b, a}].push_back({fi, t, s, false});
        }
    }
    return edges;
}

// Gives each class of corners its own vertex (copying what the class's first corner's vertex carried), and points
// the faces at them. Returns the vertex count.
int rebuildVertices(ON_Mesh& m, UnionFind& corners, bool keepNormals)
{
    const int nf = m.m_F.Count();
    const bool hasT = m.HasTextureCoordinates(), hasC = m.HasVertexColors(), hasN = keepNormals && m.HasVertexNormals();
    std::vector<int> newIndex(size_t(nf) * 4, -1);
    std::vector<int> source;  // the old vertex each new one copies
    for (int fi = 0; fi < nf; ++fi)
        for (int s = 0; s < cornerCount(m.m_F[fi]); ++s) {
            const int root = corners.find(fi * 4 + s);
            int& idx = newIndex[size_t(root)];
            if (idx < 0) {
                idx = int(source.size());
                source.push_back(m.m_F[root / 4].vi[root % 4]);
            }
        }
    ON_3dPointArray points(int(source.size()));
    ON_2fPointArray tex;
    ON_SimpleArray<ON_Color> colors;
    ON_3fVectorArray normals;
    for (int v : source) {
        points.Append(m.Vertex(v));
        if (hasT) tex.Append(m.m_T[v]);
        if (hasC) colors.Append(m.m_C[v]);
        if (hasN) normals.Append(m.m_N[v]);
    }
    for (int fi = 0; fi < nf; ++fi) {
        ON_MeshFace& f = m.m_F[fi];
        const int k = cornerCount(f);
        int vi[4];
        for (int s = 0; s < k; ++s) vi[s] = newIndex[size_t(corners.find(fi * 4 + s))];
        if (k == 3) vi[3] = vi[2];
        for (int s = 0; s < 4; ++s) f.vi[s] = vi[s];
    }
    const bool doubles = m.HasDoublePrecisionVertices();
    m.m_V.SetCount(0);
    m.m_dV.SetCount(0);
    for (int i = 0; i < points.Count(); ++i) m.m_V.Append(ON_3fPoint(points[i]));
    if (doubles) m.m_dV = points;
    m.m_T = tex;
    m.m_C = colors;
    m.m_N = normals;
    m.m_S.Destroy();
    m.m_K.Destroy();
    m.m_H.Destroy();
    m.DestroyRuntimeCache(true);
    return m.m_V.Count();
}

void freshNormals(ON_Mesh& m)
{
    m.m_N.Destroy();
    m.m_FN.Destroy();
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
}

}  // namespace

int weldMesh(ON_Mesh& m, double angle, double tol)
{
    const int nf = m.m_F.Count();
    if (!nf) return m.m_V.Count();
    const std::vector<int> place = placeIds(m, tol);
    std::vector<ON_3dVector> normal(static_cast<size_t>(nf));
    for (int fi = 0; fi < nf; ++fi) normal[size_t(fi)] = faceNormal(m, fi);
    UnionFind corners(nf * 4);
    // Corners already sharing a vertex stay together.
    std::vector<int> firstCorner(size_t(m.m_V.Count()), -1);
    for (int fi = 0; fi < nf; ++fi)
        for (int s = 0; s < cornerCount(m.m_F[fi]); ++s) {
            int& c = firstCorner[size_t(m.m_F[fi].vi[s])];
            if (c < 0) c = fi * 4 + s;
            else corners.join(c, fi * 4 + s);
        }
    // Across each edge (matched by place) whose faces bend less than the angle, both ends become one.
    const bool all = angle >= 180;
    for (const auto& [key, uses] : edgesBy(m, place))
        for (size_t i = 0; i < uses.size(); ++i)
            for (size_t j = i + 1; j < uses.size(); ++j) {
                const EdgeUse &a = uses[i], &b = uses[j];
                if (!all && angleBetween(normal[size_t(a.face)], normal[size_t(b.face)]) > angle + 1e-9) continue;
                corners.join(a.face * 4 + a.slotA, b.face * 4 + b.slotA);
                corners.join(a.face * 4 + a.slotB, b.face * 4 + b.slotB);
            }
    // With 180, everything at one place (also where faces only touch at a corner).
    if (all) {
        std::map<int, int> first;
        for (int fi = 0; fi < nf; ++fi)
            for (int s = 0; s < cornerCount(m.m_F[fi]); ++s) {
                const auto [it, added] = first.emplace(place[size_t(m.m_F[fi].vi[s])], fi * 4 + s);
                if (!added) corners.join(it->second, fi * 4 + s);
            }
    }
    const int n = rebuildVertices(m, corners, false);
    freshNormals(m);
    return n;
}

int unweldMesh(ON_Mesh& m, double angle, bool modifyNormals)
{
    const int nf = m.m_F.Count();
    if (!nf) return m.m_V.Count();
    std::vector<ON_3dVector> normal(static_cast<size_t>(nf));
    for (int fi = 0; fi < nf; ++fi) normal[size_t(fi)] = faceNormal(m, fi);
    std::vector<int> own(size_t(m.m_V.Count()));
    std::iota(own.begin(), own.end(), 0);
    UnionFind corners(nf * 4);
    // Corners of one vertex stay together across the edges that are not split.
    for (const auto& [key, uses] : edgesBy(m, own))
        for (size_t i = 0; i < uses.size(); ++i)
            for (size_t j = i + 1; j < uses.size(); ++j) {
                const EdgeUse &a = uses[i], &b = uses[j];
                if (angle <= 0 || angleBetween(normal[size_t(a.face)], normal[size_t(b.face)]) > angle + 1e-9) continue;
                corners.join(a.face * 4 + a.slotA, b.face * 4 + b.slotA);
                corners.join(a.face * 4 + a.slotB, b.face * 4 + b.slotB);
            }
    const int n = rebuildVertices(m, corners, !modifyNormals);
    if (modifyNormals) freshNormals(m);
    else {
        m.m_FN.Destroy();
        m.ComputeFaceNormals();
    }
    return n;
}

int unifyMeshNormals(ON_Mesh& m)
{
    const int nf = m.m_F.Count();
    if (!nf) return 0;
    const EdgeMap edges = edgesBy(m, placeIds(m, 0));
    // Each face's edges, to walk from face to face.
    std::vector<std::vector<const std::vector<EdgeUse>*>> around(static_cast<size_t>(nf));
    for (const auto& [key, uses] : edges)
        for (const EdgeUse& u : uses) around[size_t(u.face)].push_back(&uses);
    std::vector<int> piece(size_t(nf), -1);
    std::vector<char> turn(size_t(nf), 0);
    int turned = 0;
    for (int seed = 0; seed < nf; ++seed) {
        if (piece[size_t(seed)] >= 0) continue;
        std::vector<int> faces{seed};
        bool closed = true;
        piece[size_t(seed)] = seed;
        std::queue<int> todo;
        todo.push(seed);
        while (!todo.empty()) {
            const int f = todo.front();
            todo.pop();
            for (const auto* uses : around[size_t(f)]) {
                if (uses->size() != 2) {
                    closed = false;  // an open edge, or more than two faces on it: not walked across
                    continue;
                }
                const EdgeUse& me = (*uses)[0].face == f ? (*uses)[0] : (*uses)[1];
                const EdgeUse& other = (*uses)[0].face == f ? (*uses)[1] : (*uses)[0];
                if (other.face == f || piece[size_t(other.face)] >= 0) continue;
                // Neighbours agree when they go along the shared edge opposite ways.
                const bool myWay = me.forward != bool(turn[size_t(f)]);
                turn[size_t(other.face)] = char(other.forward == myWay);
                piece[size_t(other.face)] = seed;
                faces.push_back(other.face);
                todo.push(other.face);
            }
        }
        for (int f : faces)
            if (turn[size_t(f)]) m.m_F[f].Flip();
        if (closed) {
            const ON_3dPoint o = m.Vertex(m.m_F[seed].vi[0]);
            double v = 0;
            for (int f : faces) {
                const ON_MeshFace& F = m.m_F[f];
                const ON_3dPoint a = m.Vertex(F.vi[0]), b = m.Vertex(F.vi[1]), c = m.Vertex(F.vi[2]), d = m.Vertex(F.vi[3]);
                v += ON_CrossProduct(a - o, b - o) * (c - o);
                if (F.IsQuad()) v += ON_CrossProduct(a - o, c - o) * (d - o);
            }
            if (v < 0)
                for (int f : faces) {
                    m.m_F[f].Flip();
                    turn[size_t(f)] = char(!turn[size_t(f)]);
                }
        }
        for (int f : faces) turned += turn[size_t(f)] ? 1 : 0;
    }
    m.DestroyRuntimeCache(true);
    if (turned) freshNormals(m);
    return turned;
}

void rebuildMeshNormals(ON_Mesh& m)
{
    m.DestroyRuntimeCache(true);
    freshNormals(m);
}

}  // namespace dn
