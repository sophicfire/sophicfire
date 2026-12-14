// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshEdgeEdit.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <numeric>
#include <set>

#include "core/MeshEditing.h"

namespace dn {

namespace {

int cornerCount(const ON_MeshFace& f) { return f.IsQuad() ? 4 : 3; }

ON_3dVector polygonNormal(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n = ON_3dVector::ZeroVector;
    if (p.size() == 3) n = ON_CrossProduct(p[1] - p[0], p[2] - p[0]);
    else if (p.size() == 4) n = ON_CrossProduct(p[2] - p[0], p[3] - p[1]);
    return n;
}

ON_3dPoint vertexAt(const ON_Mesh& m, int vi) { return m.Vertex(vi); }

// The mesh vertices of the topology vertex.
std::vector<int> meshVerticesOf(const ON_MeshTopology& top, int tv)
{
    const ON_MeshTopologyVertex& v = top.m_topv[tv];
    return std::vector<int>(v.m_vi, v.m_vi + v.m_v_count);
}

// The topology vertices joined to `tv` by an edge.
std::set<int> neighbours(const ON_MeshTopology& top, int tv)
{
    std::set<int> out;
    const ON_MeshTopologyVertex& v = top.m_topv[tv];
    for (int k = 0; k < v.m_tope_count; ++k) {
        const ON_MeshTopologyEdge& e = top.m_tope[v.m_topei[k]];
        out.insert(e.m_topvi[0] == tv ? e.m_topvi[1] : e.m_topvi[0]);
    }
    return out;
}

bool onBoundary(const ON_MeshTopology& top, int tv)
{
    const ON_MeshTopologyVertex& v = top.m_topv[tv];
    for (int k = 0; k < v.m_tope_count; ++k)
        if (top.m_tope[v.m_topei[k]].m_topf_count == 1) return true;
    return false;
}

// Faces that used to be listed, now kept or dropped, ready to go back into the mesh.
void finish(ON_Mesh& m)
{
    m.RemoveAllNgons();
    m.m_FN.Destroy();
    m.CullUnusedVertices();
    freshNormals(m);
}

// The topology vertices merge into one vertex at `target`. Faces left with fewer than three corners go; a quad left
// with three becomes a triangle. Refused when faces would lie on each other or turn over.
MeshEditResult mergePlaces(ON_Mesh& mesh, const std::vector<int>& places, const ON_3dPoint& target)
{
    if (places.empty()) return {false, "Nothing to merge."};
    const ON_MeshTopology& top = mesh.Topology();
    const int nv = mesh.m_V.Count();
    // Each mesh vertex's place, with the merged places as one.
    std::vector<int> place(size_t(nv), -1);
    for (int i = 0; i < nv; ++i) place[size_t(i)] = top.m_topv_map[i];
    std::vector<int> map(static_cast<size_t>(nv));
    std::iota(map.begin(), map.end(), 0);
    const int keepPlace = places[0];
    const int rep = top.m_topv[keepPlace].m_vi[0];
    std::set<int> merged(places.begin(), places.end());
    for (int tv : places)
        for (int vi : meshVerticesOf(top, tv)) {
            map[size_t(vi)] = rep;
            place[size_t(vi)] = keepPlace;
        }
    auto at = [&](int vi) { return vi == rep ? target : vertexAt(mesh, vi); };

    std::vector<ON_MeshFace> kept;
    std::map<std::vector<int>, std::pair<int, bool>> seen;  // sorted places -> (a face, changed)
    for (int fi = 0; fi < mesh.m_F.Count(); ++fi) {
        const ON_MeshFace& f = mesh.m_F[fi];
        const int n = cornerCount(f);
        int c[4];
        bool changed = false;
        for (int k = 0; k < n; ++k) {
            c[k] = map[size_t(f.vi[k])];
            changed = changed || c[k] != f.vi[k] || merged.count(place[size_t(f.vi[k])]);
        }
        // The corners left, in order, with runs of one vertex as one.
        std::vector<int> left;
        for (int k = 0; k < n; ++k)
            if (left.empty() || left.back() != c[k]) left.push_back(c[k]);
        while (left.size() > 1 && left.front() == left.back()) left.pop_back();
        std::set<int> distinct(left.begin(), left.end());
        if (left.size() < 3 || distinct.size() != left.size()) continue;  // gone (or a quad folded onto itself)
        if (changed) {
            std::vector<ON_3dPoint> before, after;
            for (int k = 0; k < n; ++k) before.push_back(vertexAt(mesh, f.vi[k]));
            for (int v : left) after.push_back(at(v));
            const ON_3dVector n0 = polygonNormal(before), n1 = polygonNormal(after);
            const double scale = std::max(n0.Length(), 1e-300);
            if (n1.Length() <= 1e-9 * scale)
                return {false, "A face next to it would be left with no area."};
            if (n0 * n1 < 0) return {false, "A face next to it would turn over (the mesh would fold onto itself)."};
        }
        std::vector<int> key;
        for (int v : left) key.push_back(place[size_t(v)]);
        std::sort(key.begin(), key.end());
        auto it = seen.find(key);
        if (it != seen.end() && (changed || it->second.second))
            return {false, "Two faces would lie on each other."};
        seen.emplace(key, std::make_pair(fi, changed));
        ON_MeshFace g;
        g.vi[0] = left[0], g.vi[1] = left[1], g.vi[2] = left[2], g.vi[3] = left.size() == 4 ? left[3] : left[2];
        kept.push_back(g);
    }
    if (kept.empty()) return {false, "No face would be left."};
    ON_Mesh out(mesh);
    out.SetVertex(rep, target);
    out.m_F.SetCount(0);
    for (const ON_MeshFace& f : kept) out.m_F.Append(f);
    finish(out);
    if (!out.IsValid()) return {false, "The mesh would not be valid afterwards."};
    mesh = std::move(out);
    return {true, {}};
}

ON_3dPoint centreOf(const ON_Mesh& mesh, const std::vector<int>& places)
{
    const ON_MeshTopology& top = mesh.Topology();
    ON_3dPoint c = ON_3dPoint::Origin;
    for (int tv : places) c += vertexAt(mesh, top.m_topv[tv].m_vi[0]);
    return c / double(std::max<size_t>(places.size(), 1));
}

// The corner of face `fi` at topology vertex `tv`, or -1.
int cornerAt(const ON_Mesh& mesh, const ON_MeshTopology& top, int fi, int tv)
{
    const ON_MeshFace& f = mesh.m_F[fi];
    for (int k = 0; k < cornerCount(f); ++k)
        if (top.m_topv_map[f.vi[k]] == tv) return k;
    return -1;
}

// Sets the faces around topology vertex `tv` so that faces meeting across an edge not in `cut` share one mesh vertex
// there and faces kept apart by cut edges have their own. Works on `out`, a copy of `mesh` (whose topology is read).
void regroup(const ON_Mesh& mesh, const ON_MeshTopology& top, ON_Mesh& out, int tv, const std::set<int>& cut)
{
    // The corners at tv: (face, corner).
    std::vector<std::pair<int, int>> corners;
    std::map<int, int> slot;  // face -> its index in corners
    const ON_MeshTopologyVertex& v = top.m_topv[tv];
    for (int k = 0; k < v.m_tope_count; ++k) {
        const ON_MeshTopologyEdge& e = top.m_tope[v.m_topei[k]];
        for (int j = 0; j < e.m_topf_count; ++j) {
            const int fi = e.m_topfi[j];
            if (slot.count(fi)) continue;
            const int c = cornerAt(mesh, top, fi, tv);
            if (c < 0) continue;
            slot[fi] = int(corners.size());
            corners.emplace_back(fi, c);
        }
    }
    std::vector<int> parent(corners.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
    for (int k = 0; k < v.m_tope_count; ++k) {
        const int ei = v.m_topei[k];
        if (cut.count(ei)) continue;
        const ON_MeshTopologyEdge& e = top.m_tope[ei];
        for (int j = 1; j < e.m_topf_count; ++j) {
            const auto a = slot.find(e.m_topfi[0]), b = slot.find(e.m_topfi[j]);
            if (a != slot.end() && b != slot.end()) parent[size_t(root(a->second))] = root(b->second);
        }
    }
    // Each group keeps the mesh vertex most of its corners use, unless another group took it first.
    std::map<int, std::vector<int>> groups;
    for (size_t i = 0; i < corners.size(); ++i) groups[root(int(i))].push_back(int(i));
    std::set<int> used;
    for (auto& [r, members] : groups) {
        std::map<int, int> votes;
        for (int i : members) ++votes[mesh.m_F[corners[size_t(i)].first].vi[corners[size_t(i)].second]];
        int best = -1, bestVotes = -1;
        for (const auto& [vi, n] : votes)
            if (!used.count(vi) && n > bestVotes) best = vi, bestVotes = n;
        if (best < 0) best = appendVertexCopy(out, votes.begin()->first);
        used.insert(best);
        for (int i : members) {
            ON_MeshFace& f = out.m_F[corners[size_t(i)].first];
            const int c = corners[size_t(i)].second;
            const bool tri = !f.IsQuad();
            f.vi[c] = best;
            if (tri && c == 2) f.vi[3] = best;
        }
    }
}

// The edges whose faces do not share mesh vertices at both ends.
std::set<int> cutEdges(const ON_Mesh& mesh)
{
    std::set<int> out;
    const ON_MeshTopology& top = mesh.Topology();
    for (int ei = 0; ei < top.m_tope.Count(); ++ei)
        if (!meshEdgeWelded(mesh, ei)) out.insert(ei);
    return out;
}

MeshEditResult regroupEdge(ON_Mesh& mesh, int topEdge, bool weld)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topEdge < 0 || topEdge >= top.m_tope.Count()) return {false, "That is not an edge of the mesh."};
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    if (e.m_topf_count < 2) return {false, "The edge is on the mesh's boundary: it has faces on one side only."};
    std::set<int> cut = cutEdges(mesh);
    const bool was = !cut.count(topEdge);
    if (weld == was) return {false, weld ? "The edge is welded already." : "The edge is unwelded already."};
    if (weld) cut.erase(topEdge);
    else cut.insert(topEdge);
    ON_Mesh out(mesh);
    regroup(mesh, top, out, e.m_topvi[0], cut);
    regroup(mesh, top, out, e.m_topvi[1], cut);
    finish(out);
    if (!out.IsValid()) return {false, "The mesh would not be valid afterwards."};
    mesh = std::move(out);
    return {true, {}};
}

}  // namespace

int findMeshVertex(const ON_Mesh& mesh, const ON_3dPoint& p, double tolerance)
{
    const ON_MeshTopology& top = mesh.Topology();
    int best = -1;
    double bestD = tolerance;
    for (int tv = 0; tv < top.m_topv.Count(); ++tv) {
        const double d = vertexAt(mesh, top.m_topv[tv].m_vi[0]).DistanceTo(p);
        if (d <= bestD) bestD = d, best = tv;
    }
    return best;
}

int findMeshEdge(const ON_Mesh& mesh, const ON_3dPoint& a, const ON_3dPoint& b, double tolerance)
{
    const int va = findMeshVertex(mesh, a, tolerance), vb = findMeshVertex(mesh, b, tolerance);
    if (va < 0 || vb < 0 || va == vb) return -1;
    const ON_MeshTopology& top = mesh.Topology();
    const ON_MeshTopologyVertex& v = top.m_topv[va];
    for (int k = 0; k < v.m_tope_count; ++k) {
        const ON_MeshTopologyEdge& e = top.m_tope[v.m_topei[k]];
        if ((e.m_topvi[0] == va && e.m_topvi[1] == vb) || (e.m_topvi[0] == vb && e.m_topvi[1] == va)) return v.m_topei[k];
    }
    return -1;
}

int findMeshFace(const ON_Mesh& mesh, const std::vector<ON_3dPoint>& corners, double tolerance)
{
    std::vector<int> want;
    for (const ON_3dPoint& p : corners) {
        const int tv = findMeshVertex(mesh, p, tolerance);
        if (tv < 0) return -1;
        want.push_back(tv);
    }
    std::sort(want.begin(), want.end());
    const ON_MeshTopology& top = mesh.Topology();
    for (int fi = 0; fi < mesh.m_F.Count(); ++fi) {
        const ON_MeshFace& f = mesh.m_F[fi];
        std::vector<int> has;
        for (int k = 0; k < cornerCount(f); ++k) has.push_back(top.m_topv_map[f.vi[k]]);
        std::sort(has.begin(), has.end());
        if (has == want) return fi;
    }
    return -1;
}

ON_Line meshEdgeLine(const ON_Mesh& mesh, int topEdge)
{
    const ON_MeshTopology& top = mesh.Topology();
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    return ON_Line(vertexAt(mesh, top.m_topv[e.m_topvi[0]].m_vi[0]), vertexAt(mesh, top.m_topv[e.m_topvi[1]].m_vi[0]));
}

std::vector<ON_3dPoint> meshFaceCorners(const ON_Mesh& mesh, int face)
{
    std::vector<ON_3dPoint> out;
    const ON_MeshFace& f = mesh.m_F[face];
    for (int k = 0; k < cornerCount(f); ++k) out.push_back(vertexAt(mesh, f.vi[k]));
    return out;
}

bool meshEdgeWelded(const ON_Mesh& mesh, int topEdge)
{
    const ON_MeshTopology& top = mesh.Topology();
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    for (int end = 0; end < 2; ++end) {
        int shared = -1;
        for (int j = 0; j < e.m_topf_count; ++j) {
            const int c = cornerAt(mesh, top, e.m_topfi[j], e.m_topvi[end]);
            if (c < 0) continue;
            const int vi = mesh.m_F[e.m_topfi[j]].vi[c];
            if (shared < 0) shared = vi;
            else if (shared != vi) return false;
        }
    }
    return true;
}

MeshEditResult collapseMeshEdge(ON_Mesh& mesh, int topEdge)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topEdge < 0 || topEdge >= top.m_tope.Count()) return {false, "That is not an edge of the mesh."};
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    const int a = e.m_topvi[0], b = e.m_topvi[1];
    // The corners facing the edge in its triangles: the only places both ends may share as neighbours.
    std::set<int> apexes;
    for (int j = 0; j < e.m_topf_count; ++j) {
        const ON_MeshFace& f = mesh.m_F[e.m_topfi[j]];
        if (f.IsQuad()) continue;
        for (int k = 0; k < 3; ++k) {
            const int tv = top.m_topv_map[f.vi[k]];
            if (tv != a && tv != b) apexes.insert(tv);
        }
    }
    const std::set<int> na = neighbours(top, a), nb = neighbours(top, b);
    for (int tv : na)
        if (tv != b && nb.count(tv) && !apexes.count(tv))
            return {false, "Its ends share another neighbour: the mesh would fold onto itself there."};
    if (e.m_topf_count >= 2 && onBoundary(top, a) && onBoundary(top, b))
        return {false, "It joins two points of the mesh's boundary across the inside: the mesh would be pinched there."};
    const ON_Line l = meshEdgeLine(mesh, topEdge);
    return mergePlaces(mesh, {a, b}, l.PointAt(0.5));
}

MeshEditResult collapseMeshFace(ON_Mesh& mesh, int face)
{
    if (face < 0 || face >= mesh.m_F.Count()) return {false, "That is not a face of the mesh."};
    const ON_MeshTopology& top = mesh.Topology();
    const ON_MeshFace& f = mesh.m_F[face];
    std::vector<int> places;
    for (int k = 0; k < cornerCount(f); ++k) places.push_back(top.m_topv_map[f.vi[k]]);
    return mergePlaces(mesh, places, centreOf(mesh, places));
}

MeshEditResult collapseMeshVertex(ON_Mesh& mesh, int topVertex)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topVertex < 0 || topVertex >= top.m_topv.Count()) return {false, "That is not a vertex of the mesh."};
    std::vector<int> places{topVertex};
    for (int n : neighbours(top, topVertex)) places.push_back(n);
    if (places.size() < 2) return {false, "The vertex is joined to no other vertex."};
    return mergePlaces(mesh, places, centreOf(mesh, places));
}

MeshEditResult weldMeshVertices(ON_Mesh& mesh, const std::vector<int>& topVertices)
{
    std::vector<int> places = topVertices;
    std::sort(places.begin(), places.end());
    places.erase(std::unique(places.begin(), places.end()), places.end());
    if (places.size() < 2) return {false, "Pick at least two vertices."};
    return mergePlaces(mesh, places, centreOf(mesh, places));
}

MeshEditResult weldMeshVerticesWithin(ON_Mesh& mesh, const std::vector<int>& topVertices, double distance, int* welded)
{
    if (welded) *welded = 0;
    std::vector<ON_3dPoint> points;
    {
        const ON_MeshTopology& top = mesh.Topology();
        for (int tv : topVertices) points.push_back(vertexAt(mesh, top.m_topv[tv].m_vi[0]));
    }
    // Chains of points each within the distance of another.
    std::vector<int> parent(points.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int i) { return parent[size_t(i)] == i ? i : parent[size_t(i)] = root(parent[size_t(i)]); };
    for (size_t i = 0; i < points.size(); ++i)
        for (size_t j = i + 1; j < points.size(); ++j)
            if (points[i].DistanceTo(points[j]) <= distance) parent[size_t(root(int(i)))] = root(int(j));
    std::map<int, std::vector<ON_3dPoint>> groups;
    for (size_t i = 0; i < points.size(); ++i) groups[root(int(i))].push_back(points[i]);
    std::string why;
    int done = 0;
    for (const auto& [r, pts] : groups) {
        if (pts.size() < 2) continue;
        // The places are found again: each weld changes the mesh's vertex numbering.
        std::vector<int> places;
        for (const ON_3dPoint& p : pts)
            if (const int tv = findMeshVertex(mesh, p, 1e-9 + 1e-12 * p.DistanceTo(ON_3dPoint::Origin)); tv >= 0) places.push_back(tv);
        const MeshEditResult r1 = weldMeshVertices(mesh, places);
        if (r1) ++done;
        else why = r1.why;
    }
    if (welded) *welded = done;
    if (!done) return {false, why.empty() ? "No two of the vertices are within that distance of each other." : why};
    return {true, why};
}

MeshEditResult splitMeshEdge(ON_Mesh& mesh, int topEdge, const ON_3dPoint& at)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topEdge < 0 || topEdge >= top.m_tope.Count()) return {false, "That is not an edge of the mesh."};
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    const ON_Line l = meshEdgeLine(mesh, topEdge);
    double t = 0.5;
    if (at.IsValid()) l.ClosestPointTo(at, &t);
    const double len = l.Length();
    if (!(len > 0)) return {false, "The edge has no length."};
    t = std::clamp(t, 0.0, 1.0);
    if (t * len < 1e-6 * len + 1e-9 || (1 - t) * len < 1e-6 * len + 1e-9)
        return {false, "The point is at an end of the edge: pick a point between its ends."};
    const ON_3dPoint p = l.PointAt(t);
    ON_Mesh out(mesh);
    // One new vertex for each pair of mesh vertices the faces use along the edge (an unwelded edge gets one per side).
    std::map<std::pair<int, int>, int> made;
    std::vector<ON_MeshFace> added;
    for (int j = 0; j < e.m_topf_count; ++j) {
        const int fi = e.m_topfi[j];
        ON_MeshFace f = mesh.m_F[fi];
        const int n = cornerCount(f);
        int k0 = -1;
        for (int k = 0; k < n; ++k) {
            const int t0 = top.m_topv_map[f.vi[k]], t1 = top.m_topv_map[f.vi[(k + 1) % n]];
            if ((t0 == e.m_topvi[0] && t1 == e.m_topvi[1]) || (t0 == e.m_topvi[1] && t1 == e.m_topvi[0])) k0 = k;
        }
        if (k0 < 0) continue;
        const int va = f.vi[k0], vb = f.vi[(k0 + 1) % n];
        const auto key = std::make_pair(std::min(va, vb), std::max(va, vb));
        auto it = made.find(key);
        int m;
        if (it != made.end()) m = it->second;
        else {
            m = appendVertexCopy(out, va);
            out.SetVertex(m, p);
            made[key] = m;
        }
        // Corners from vb round to va (the rest of the face).
        std::vector<int> rest;
        for (int k = 1; k < n; ++k) rest.push_back(f.vi[(k0 + k) % n]);  // vb ... (the corner before va)
        // Two faces: va, m, (last of rest) ... and m, vb, ..., (last of rest).
        ON_MeshFace f1, f2;
        if (n == 3) {
            const int c = rest[1];
            f1.vi[0] = va, f1.vi[1] = m, f1.vi[2] = f1.vi[3] = c;
            f2.vi[0] = m, f2.vi[1] = vb, f2.vi[2] = f2.vi[3] = c;
        } else {
            const int c = rest[1], d = rest[2];
            f1.vi[0] = va, f1.vi[1] = m, f1.vi[2] = f1.vi[3] = d;
            f2.vi[0] = m, f2.vi[1] = vb, f2.vi[2] = c, f2.vi[3] = d;
        }
        out.m_F[fi] = f1;
        added.push_back(f2);
    }
    if (made.empty()) return {false, "No face uses that edge."};
    for (const ON_MeshFace& f : added) out.m_F.Append(f);
    finish(out);
    if (!out.IsValid()) return {false, "The mesh would not be valid afterwards."};
    mesh = std::move(out);
    return {true, {}};
}

MeshEditResult swapMeshEdge(ON_Mesh& mesh, int topEdge)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topEdge < 0 || topEdge >= top.m_tope.Count()) return {false, "That is not an edge of the mesh."};
    const ON_MeshTopologyEdge& e = top.m_tope[topEdge];
    if (e.m_topf_count != 2) return {false, "Only an edge with a triangle on each side can be swapped."};
    const int f1 = e.m_topfi[0], f2 = e.m_topfi[1];
    if (mesh.m_F[f1].IsQuad() || mesh.m_F[f2].IsQuad()) return {false, "Only an edge with a triangle on each side can be swapped."};
    // f1 runs a -> b -> c; f2 should run b -> a -> d (the same way round).
    auto rotate = [&](int fi, int from) {
        const ON_MeshFace& f = mesh.m_F[fi];
        for (int k = 0; k < 3; ++k)
            if (top.m_topv_map[f.vi[k]] == from) return std::array<int, 3>{f.vi[k], f.vi[(k + 1) % 3], f.vi[(k + 2) % 3]};
        return std::array<int, 3>{-1, -1, -1};
    };
    std::array<int, 3> t1 = rotate(f1, e.m_topvi[0]);
    if (top.m_topv_map[t1[1]] != e.m_topvi[1]) t1 = rotate(f1, e.m_topvi[1]);
    const int a = t1[0], b = t1[1], c = t1[2];
    const std::array<int, 3> t2 = rotate(f2, top.m_topv_map[b]);
    if (t2[0] < 0 || top.m_topv_map[t2[1]] != top.m_topv_map[a])
        return {false, "The two faces along the edge face opposite ways; unify the mesh's normals first."};
    const int d = t2[2];
    const int tc = top.m_topv_map[c], td = top.m_topv_map[d];
    if (tc == td) return {false, "The two triangles share all their corners."};
    if (neighbours(top, tc).count(td)) return {false, "The other diagonal is an edge of the mesh already."};
    const ON_3dVector before = polygonNormal({vertexAt(mesh, a), vertexAt(mesh, b), vertexAt(mesh, c)}) +
                               polygonNormal({vertexAt(mesh, b), vertexAt(mesh, a), vertexAt(mesh, d)});
    const ON_3dVector n1 = polygonNormal({vertexAt(mesh, a), vertexAt(mesh, d), vertexAt(mesh, c)});
    const ON_3dVector n2 = polygonNormal({vertexAt(mesh, d), vertexAt(mesh, b), vertexAt(mesh, c)});
    if (n1 * before <= 0 || n2 * before <= 0 || n1.Length() < 1e-12 || n2.Length() < 1e-12)
        return {false, "The two triangles do not make a convex quad: the other diagonal would run outside it."};
    ON_Mesh out(mesh);
    ON_MeshFace g1, g2;
    g1.vi[0] = a, g1.vi[1] = d, g1.vi[2] = g1.vi[3] = c;
    g2.vi[0] = d, g2.vi[1] = t2[0], g2.vi[2] = g2.vi[3] = c;
    out.m_F[f1] = g1;
    out.m_F[f2] = g2;
    finish(out);
    if (!out.IsValid()) return {false, "The mesh would not be valid afterwards."};
    mesh = std::move(out);
    return {true, {}};
}

MeshEditResult weldMeshEdge(ON_Mesh& mesh, int topEdge) { return regroupEdge(mesh, topEdge, true); }
MeshEditResult unweldMeshEdge(ON_Mesh& mesh, int topEdge) { return regroupEdge(mesh, topEdge, false); }

MeshEditResult unweldMeshVertex(ON_Mesh& mesh, int topVertex)
{
    const ON_MeshTopology& top = mesh.Topology();
    if (topVertex < 0 || topVertex >= top.m_topv.Count()) return {false, "That is not a vertex of the mesh."};
    std::set<int> cut;
    const ON_MeshTopologyVertex& v = top.m_topv[topVertex];
    for (int k = 0; k < v.m_tope_count; ++k) cut.insert(v.m_topei[k]);
    ON_Mesh out(mesh);
    regroup(mesh, top, out, topVertex, cut);
    finish(out);
    if (!out.IsValid()) return {false, "The mesh would not be valid afterwards."};
    if (out.m_V.Count() == mesh.m_V.Count()) return {false, "Each face at that vertex has a vertex of its own already."};
    mesh = std::move(out);
    return {true, {}};
}

}  // namespace dn
