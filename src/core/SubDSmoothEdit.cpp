// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "SubDSmoothEdit.h"

#include <algorithm>
#include <unordered_map>

#include "core/SubD.h"

namespace dn {

namespace {

// The faces within two rings of the marked points as a net of their own; `map`: old point -> new (-1: not in it), in the
// same order, so a smaller index stays the smaller one. `faceMap`: old face -> new, when wanted.
SubDNet patchRound(const SubDNet& net, std::vector<char> near, std::vector<int>& map, std::vector<int>* faceMap = nullptr)
{
    std::vector<char> in(net.faces.size(), 0);
    for (int ring = 0; ring < 2; ++ring) {
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (!in[f]) in[f] = std::any_of(net.faces[f].begin(), net.faces[f].end(), [&](int v) { return near[size_t(v)] != 0; });
        for (size_t f = 0; f < net.faces.size(); ++f)
            if (in[f])
                for (int v : net.faces[f]) near[size_t(v)] = 1;
    }
    SubDNet out;
    map.assign(net.pts.size(), -1);
    std::vector<char> used(net.pts.size(), 0);  // only points a chosen face uses
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (in[f])
            for (int v : net.faces[f]) used[size_t(v)] = 1;
    for (size_t v = 0; v < net.pts.size(); ++v) {
        map[v] = used[v] ? int(out.pts.size()) : -1;
        if (used[v]) out.pts.push_back(net.pts[v]);
    }
    if (faceMap) faceMap->assign(net.faces.size(), -1);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (!in[f]) continue;
        std::vector<int> F;
        for (int v : net.faces[f]) F.push_back(map[size_t(v)]);
        if (faceMap) (*faceMap)[f] = int(out.faces.size());
        out.faces.push_back(std::move(F));
    }
    auto has = [&](int v) { return v >= 0 && size_t(v) < map.size() && map[size_t(v)] >= 0; };
    for (const auto& [a, b] : net.creases)
        if (has(a) && has(b)) out.creases.insert(SubDNet::key(map[size_t(a)], map[size_t(b)]));
    for (int v : net.corners)
        if (has(v)) out.corners.insert(map[size_t(v)]);
    return out;
}

}  // namespace

NetLimit netLimit(const SubDNet& net, const std::vector<std::pair<int, int>>& edges, int levels)
{
    NetLimit out;
    out.lines.resize(edges.size());
    std::vector<char> near(net.pts.size(), 0);
    bool any = false;
    for (const auto& [a, b] : edges)
        for (int v : {a, b})
            if (v >= 0 && size_t(v) < near.size()) near[size_t(v)] = 1, any = true;
    if (!any) return out;
    std::vector<int> map;
    const SubDNet patch = patchRound(net, std::move(near), map);
    const auto s = subdOfNet(patch);
    if (!s) return out;
    const SubDShown shown = subdSmoothShown(*s, levels);
    const SubDIndex ix = subdIndex(*s);
    std::unordered_map<unsigned, std::pair<int, int>> ends;
    for (const auto& [id, ab] : ix.edges) ends[id] = ab;
    std::map<std::pair<int, int>, size_t> wireOf;
    for (size_t w = 0; w < shown.wire.size(); ++w)
        if (const auto it = ends.find(shown.wireOwner[w]); it != ends.end()) wireOf[SubDNet::key(it->second.first, it->second.second)] = w;
    std::vector<ON_3dPoint> limit(patch.pts.size(), ON_3dPoint::UnsetPoint);
    for (const auto& [id, p] : shown.vertices)
        if (const int v = ix.point(id); v >= 0 && size_t(v) < limit.size()) limit[size_t(v)] = p;
    for (size_t i = 0; i < edges.size(); ++i) {
        const auto [a, b] = edges[i];
        if (a < 0 || b < 0 || size_t(std::max(a, b)) >= map.size()) continue;
        const int pa = map[size_t(a)], pb = map[size_t(b)];
        if (pa < 0 || pb < 0) continue;
        out.points[a] = limit[size_t(pa)];
        out.points[b] = limit[size_t(pb)];
        const auto it = wireOf.find(SubDNet::key(pa, pb));
        if (it == wireOf.end()) continue;
        out.lines[i] = shown.wire[it->second];
        if (out.lines[i].front().DistanceTo(limit[size_t(pa)]) > out.lines[i].back().DistanceTo(limit[size_t(pa)]))
            std::reverse(out.lines[i].begin(), out.lines[i].end());
    }
    return out;
}

FaceLimit faceLimit(const SubDNet& net, int face, int levels)
{
    FaceLimit out;
    if (face < 0 || size_t(face) >= net.faces.size()) return out;
    std::vector<char> near(net.pts.size(), 0);
    for (int v : net.faces[size_t(face)]) near[size_t(v)] = 1;
    std::vector<int> map, faceMap;
    const SubDNet patch = patchRound(net, std::move(near), map, &faceMap);
    const auto made = subdOfNet(patch);
    if (!made) return out;
    ON_SubD& s = *made;
    const SubDIndex ix = subdIndex(s);
    const int pf = faceMap[size_t(face)];
    if (pf < 0 || size_t(pf) >= ix.faceIds.size()) return out;
    const unsigned owner = ix.faceIds[size_t(pf)];
    // The face's own part followed down the levels: each point's place on the control face carried along (a corner its
    // own, an edge's new point the middle, a face's new point the mean of its corners).
    std::unordered_map<const ON_SubDVertex*, ON_3dPoint> flat;
    std::vector<const ON_SubDFace*> faces{s.FaceFromId(owner)};
    if (!faces[0]) return out;
    for (unsigned i = 0; i < faces[0]->EdgeCount(); ++i) flat[faces[0]->Vertex(i)] = faces[0]->Vertex(i)->ControlNetPoint();
    for (int l = 0; l < levels; ++l) {
        if (!s.GlobalSubdivide(1u)) break;
        std::unordered_map<const ON_SubDVertex*, ON_3dPoint> next;
        for (const ON_SubDFace* f : faces) {
            const unsigned n = f->EdgeCount();
            ON_3dPoint mid(0, 0, 0);
            for (unsigned i = 0; i < n; ++i) {
                const ON_3dPoint p = flat[f->Vertex(i)];
                mid += p;
                if (const ON_SubDVertex* v = f->Vertex(i)->m_subd_point1) next[v] = p;
                if (const ON_SubDEdge* e = f->Edge(i); e && e->m_subd_point1) next[e->m_subd_point1] = 0.5 * (p + flat[f->Vertex((i + 1) % n)]);
            }
            if (f->m_subd_point1) next[f->m_subd_point1] = mid / double(n);
        }
        flat = std::move(next);
        faces.clear();
        ON_SubDFaceIterator fit(s);
        for (const ON_SubDFace* f = fit.FirstFace(); f; f = fit.NextFace())
            if (f->m_level_zero_face_id == owner) faces.push_back(f);
    }
    std::unordered_map<const ON_SubDVertex*, int> at;
    auto point = [&](const ON_SubDVertex* v) {
        const auto [it, fresh] = at.emplace(v, int(out.smooth.size()));
        if (fresh) {
            out.smooth.push_back(v->SurfacePoint());
            const auto f = flat.find(v);
            out.flat.push_back(f != flat.end() ? f->second : v->ControlNetPoint());
        }
        return it->second;
    };
    for (const ON_SubDFace* f : faces)
        for (unsigned i = 1; i + 1 < f->EdgeCount(); ++i) out.triangles.push_back({point(f->Vertex(0)), point(f->Vertex(i)), point(f->Vertex(i + 1))});
    return out;
}

}  // namespace dn
