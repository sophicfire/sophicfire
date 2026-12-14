// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/BevelSegments.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

#include "core/PolyEdit.h"
#include "core/PolyMesh.h"

namespace dn {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    v.Unitize();
    return v;
}

int placeOf(const std::vector<int>& F, int v)
{
    for (size_t i = 0; i < F.size(); ++i)
        if (F[i] == v) return int(i);
    return -1;
}

int at(const std::vector<int>& F, int i)
{
    const int n = int(F.size());
    return F[size_t(((i % n) + n) % n)];
}

ON_3dPoint quadratic(const ON_3dPoint& a, const ON_3dPoint& c, const ON_3dPoint& b, double t)
{
    const double u = 1 - t;
    return ON_3dPoint(u * u * a.x + 2 * u * t * c.x + t * t * b.x, u * u * a.y + 2 * u * t * c.y + t * t * b.y,
                      u * u * a.z + 2 * u * t * c.z + t * t * b.z);
}

void fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
}

}  // namespace

std::vector<int> bevelVerticesRound(std::vector<ON_3dPoint>& pts, std::vector<std::vector<int>>& faces, const std::vector<int>& points,
                                    double distance, int segments, std::string* why, bool splitSides,
                                    double bulge)
{
    if (!(distance > 0)) {
        fail(why, "The distance must be more than 0.");
        return {};
    }
    segments = std::clamp(segments, 1, 16);
    std::vector<int> made;
    std::set<int> picked(points.begin(), points.end());
    for (int v : picked) {
        if (v < 0 || v >= int(pts.size())) continue;
        // The faces round v: each with the points before (in) and after (out) v in it.
        struct Corner {
            int face, in, out;
        };
        std::vector<Corner> fan;
        for (size_t f = 0; f < faces.size(); ++f) {
            const int i = placeOf(faces[f], v);
            if (i >= 0) fan.push_back({int(f), at(faces[f], i - 1), at(faces[f], i + 1)});
        }
        if (fan.size() < 2) continue;
        // In turning order: the next face is the one whose `in` is this one's `out` (the edge they share).
        std::map<int, size_t> byIn;
        for (size_t j = 0; j < fan.size(); ++j) byIn[fan[j].in] = j;
        std::set<int> outs;
        for (const Corner& c : fan) outs.insert(c.out);
        size_t first = 0;
        bool closed = true;
        for (size_t j = 0; j < fan.size(); ++j)
            if (!outs.count(fan[j].in)) first = j, closed = false;  // an open fan starts at its open edge
        std::vector<size_t> order;
        std::vector<char> used(fan.size(), 0);
        for (size_t j = first; !used[j];) {
            used[j] = 1;
            order.push_back(j);
            auto it = byIn.find(fan[j].out);
            if (it == byIn.end()) break;
            j = it->second;
        }
        if (order.size() != fan.size()) continue;  // not one fan (a pinched point): left
        // The cut's points: one on each edge out of v (shared by the two faces using that edge).
        std::map<int, int> onEdge;
        const ON_3dPoint V = pts[size_t(v)];
        auto pointTo = [&](int w) {
            if (auto it = onEdge.find(w); it != onEdge.end()) return it->second;
            const ON_3dVector d = pts[size_t(w)] - V;
            pts.push_back(V + std::min(distance, 0.45 * d.Length()) * unit(d));
            return onEdge[w] = int(pts.size()) - 1;
        };
        std::vector<int> ring;  // in the fan's turning order
        for (size_t j : order) {
            const Corner& c = fan[j];
            auto& F = faces[size_t(c.face)];
            const int i = placeOf(F, v);
            const int a = pointTo(c.in), b = pointTo(c.out);
            F[size_t(i)] = a;
            std::vector<int> side;  // points along the cut's side a -> b (in this face's plane)
            if (splitSides && segments > 1 && closed)
                for (int m = 1; m < segments; ++m) {
                    pts.push_back(pts[size_t(a)] + (pts[size_t(b)] - pts[size_t(a)]) * (double(m) / segments));
                    side.push_back(int(pts.size()) - 1);
                }
            side.push_back(b);
            F.insert(F.begin() + i + 1, side.begin(), side.end());
            if (ring.empty() || ring.back() != a) ring.push_back(a);
            for (int q : side)
                if (ring.back() != q) ring.push_back(q);
        }
        while (ring.size() > 1 && ring.front() == ring.back()) ring.pop_back();
        if (ring.size() < 3) continue;
        // The faces use a -> b; the cap runs the other way.
        std::reverse(ring.begin(), ring.end());
        if (segments == 1 || !closed) {
            made.push_back(int(faces.size()));
            faces.push_back(ring);
            continue;
        }
        // Rounded, convex like a fillet: each ring point P on a quadratic from P to a pole over the cut's middle. Its
        // control K = P + a (V - P) lies in the old faces (V - P runs along an old edge or in an old face), so the patch
        // leaves them tangentially; the pole sits as high as the controls (mid + n a H), so the patch arrives level there.
        // Rings at t = r / segments; the last ring is the small middle face.
        const size_t k = ring.size();
        ON_3dPoint mid(0, 0, 0);
        for (int p : ring) mid += pts[size_t(p)];
        mid = mid / double(k);
        ON_3dVector n = V - mid;
        if (!n.Unitize()) {
            made.push_back(int(faces.size()));
            faces.push_back(ring);
            continue;
        }
        const double a = std::clamp(bulge, 0.0, 1.0);
        std::vector<std::vector<int>> rings{ring};
        for (int r = 1; r < segments; ++r) {
            const double t = double(r) / double(segments);
            std::vector<int> next;
            for (int p : ring) {
                const ON_3dPoint P = pts[size_t(p)];
                const ON_3dPoint K = P + (V - P) * a;
                const ON_3dPoint C = mid + n * ((K - mid) * n);
                pts.push_back(quadratic(P, K, C, t));
                next.push_back(int(pts.size()) - 1);
            }
            rings.push_back(next);
        }
        for (size_t r = 0; r + 1 < rings.size(); ++r)
            for (size_t j = 0; j < k; ++j) {
                made.push_back(int(faces.size()));
                faces.push_back({rings[r][j], rings[r][(j + 1) % k], rings[r + 1][(j + 1) % k], rings[r + 1][j]});
            }
        made.push_back(int(faces.size()));
        faces.push_back(rings.back());
    }
    if (made.empty()) fail(why, "Pick points with two or more faces round them.");
    return made;
}

namespace {

int polyFaces(const ON_Mesh& m)
{
    const PolyMesh pm = polyFromMesh(m);
    return int(pm.f.size());
}

}  // namespace

MeshBevelResult bevelMeshVertices(const ON_Mesh& mesh, const std::vector<int>& vertices, double distance, int segments)
{
    MeshBevelResult r;
    PolyMesh pm = polyFromMesh(mesh);
    r.facesBefore = int(pm.f.size());
    if (pm.v.empty()) return r.why = "The mesh has no faces to bevel.", r;
    std::vector<int> pts;
    for (int v : vertices)
        if (v >= 0 && v < int(pm.v.size())) pts.push_back(v);
    std::string why;
    const std::vector<int> made = bevelVerticesRound(pm.v, pm.f, pts, distance, segments, &why, true);
    if (made.empty()) return r.why = why, r;
    std::set<int> picked(pts.begin(), pts.end());
    for (int v : picked) {
        bool used = false;
        for (const auto& F : pm.f) used = used || placeOf(F, v) >= 0;
        r.done += used ? 0 : 1;
    }
    pm.compact();
    pm.resetParents();
    r.mesh = meshFromPoly(pm);
    r.facesAfter = int(pm.f.size());
    r.ok = r.mesh.FaceCount() > 0;
    if (!r.ok) r.why = "The bevelled mesh came out empty.";
    return r;
}

MeshBevelResult bevelMeshEdges(const ON_Mesh& mesh, const std::vector<std::pair<int, int>>& edges, double width, int segments)
{
    MeshBevelResult r;
    PolyEdit e;
    e.pm = polyFromMesh(mesh);
    r.facesBefore = int(e.pm.f.size());
    if (e.pm.v.empty()) return r.why = "The mesh has no faces to bevel.", r;
    if (!(width > 0)) return r.why = "The width must be more than 0.", r;
    const std::vector<ON_3dPoint> orig = e.pm.v;
    e.begin();
    std::vector<EdgeKey> keys;
    for (auto [a, b] : edges) keys.push_back(edgeKey(a, b));
    std::string err;
    if (!bevelEdges(e, keys, width, &r.done, err)) return r.why = err, r;
    segments = std::clamp(segments, 1, 16);
    PolyMesh& pm = e.pm;
    if (segments > 1) {
        const auto* strip = e.flags("strip");
        // Each strip's two short ends (corners from the same old point): points along a quadratic through that old point.
        std::map<std::pair<int, int>, std::vector<int>> along;  // (p, q) p < q -> points from p to q
        auto bend = [&](int p, int q, int src) -> std::vector<int> {
            const auto key = std::make_pair(std::min(p, q), std::max(p, q));
            if (auto it = along.find(key); it != along.end()) {
                std::vector<int> v = it->second;
                if (p > q) std::reverse(v.begin(), v.end());
                return v;
            }
            std::vector<int> v;
            const ON_3dPoint A = pm.v[size_t(key.first)], B = pm.v[size_t(key.second)], C = orig[size_t(src)];
            for (int i = 1; i < segments; ++i) v.push_back(e.addPoint(quadratic(A, C, B, double(i) / segments), src));
            along[key] = v;
            if (p > q) std::reverse(v.begin(), v.end());
            return v;
        };
        struct Strip {
            std::vector<int> a, b;  // the two short ends, each from the long side 0 to long side 1
        };
        std::map<int, Strip> strips;
        for (size_t f = 0; strip && f < pm.f.size(); ++f) {
            if (!(*strip)[f] || pm.f[f].size() != 4) continue;
            const auto& F = pm.f[f];
            int rot = -1;
            for (int s = 0; s < 2; ++s)
                if (e.ptSrc[size_t(F[size_t(s)])] == e.ptSrc[size_t(F[size_t(s + 1)])] &&
                    e.ptSrc[size_t(F[size_t(s + 2)])] == e.ptSrc[size_t(F[size_t((s + 3) % 4)])])
                    rot = s;
            if (rot < 0) continue;
            const int c0 = F[size_t(rot)], c1 = F[size_t(rot + 1)], c2 = F[size_t(rot + 2)], c3 = F[size_t((rot + 3) % 4)];
            // c0 -> c1 one short end, c2 -> c3 the other (both read as the face runs).
            Strip s;
            s.a.push_back(c0);
            for (int x : bend(c0, c1, e.ptSrc[size_t(c0)])) s.a.push_back(x);
            s.a.push_back(c1);
            s.b.push_back(c3);
            for (int x : bend(c3, c2, e.ptSrc[size_t(c3)])) s.b.push_back(x);
            s.b.push_back(c2);
            strips[int(f)] = s;
        }
        // Every other face takes the new points on its sides; each strip becomes its rows.
        std::vector<std::vector<int>> F2;
        std::vector<int> parent2;
        for (size_t f = 0; f < pm.f.size(); ++f) {
            if (auto it = strips.find(int(f)); it != strips.end()) {
                const Strip& s = it->second;
                for (int i = 0; i < segments; ++i) {
                    F2.push_back({s.a[size_t(i)], s.a[size_t(i + 1)], s.b[size_t(i + 1)], s.b[size_t(i)]});
                    parent2.push_back(pm.parent[f]);
                }
                continue;
            }
            const auto& F = pm.f[f];
            std::vector<int> G;
            for (size_t i = 0; i < F.size(); ++i) {
                const int p = F[i], q = F[(i + 1) % F.size()];
                G.push_back(p);
                const auto key = std::make_pair(std::min(p, q), std::max(p, q));
                if (auto it = along.find(key); it != along.end()) {
                    std::vector<int> v = it->second;
                    if (p > q) std::reverse(v.begin(), v.end());
                    G.insert(G.end(), v.begin(), v.end());
                }
            }
            F2.push_back(G);
            parent2.push_back(pm.parent[f]);
        }
        pm.f = std::move(F2);
        pm.parent = std::move(parent2);
    }
    pm.compact();
    pm.resetParents();
    r.mesh = meshFromPoly(pm);
    r.facesAfter = int(pm.f.size());
    r.ok = r.mesh.FaceCount() > 0;
    if (!r.ok) r.why = "The bevelled mesh came out empty.";
    (void)polyFaces;
    return r;
}

std::vector<ON_Line> bevelPreviewEdges(const ON_Mesh& before, const ON_Mesh& after)
{
    const double tol = 1e-6 * std::max(1.0, before.BoundingBox().Diagonal().Length());
    auto key = [tol](const ON_3dPoint& p) { return std::array<long long, 3>{std::llround(p.x / tol), std::llround(p.y / tol), std::llround(p.z / tol)}; };
    std::set<std::array<long long, 3>> old;
    for (int v = 0; v < before.VertexCount(); ++v) old.insert(key(before.Vertex(v)));
    const ON_MeshTopology& top = after.Topology();
    std::vector<ON_Line> out;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        const ON_Line l(top.TopVertexPoint(E.m_topvi[0]), top.TopVertexPoint(E.m_topvi[1]));
        if (old.count(key(l.from)) && old.count(key(l.to))) continue;
        if (E.m_topf_count == 2) {
            ON_3dVector n[2];
            bool ok = true;
            for (int k = 0; k < 2; ++k) {
                const ON_MeshFace& F = after.m_F[E.m_topfi[k]];
                n[k] = ON_CrossProduct(after.Vertex(F.vi[2]) - after.Vertex(F.vi[0]), after.Vertex(F.vi[3]) - after.Vertex(F.vi[1]));
                if (F.IsTriangle()) n[k] = ON_CrossProduct(after.Vertex(F.vi[1]) - after.Vertex(F.vi[0]), after.Vertex(F.vi[2]) - after.Vertex(F.vi[0]));
                ok = n[k].Unitize() && ok;
            }
            if (ok && n[0] * n[1] > 0.99999) continue;
        }
        out.push_back(l);
    }
    return out;
}

}  // namespace dn
