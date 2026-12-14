// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Polygroups (docs/commands/remesh_retopo.md). See Polygroups.h.
#include "core/Polygroups.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <list>
#include <mutex>
#include <numeric>
#include <set>

#include "core/SubD.h"

namespace dn {

const wchar_t* const kPolygroupsKey = L"dnurbs.polygroups";

namespace {

struct UF {
    std::vector<int> p;
    explicit UF(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int x)
    {
        while (p[size_t(x)] != x) x = p[size_t(x)] = p[size_t(p[size_t(x)])];
        return x;
    }
    void join(int a, int b) { p[size_t(find(a))] = find(b); }
};

std::string userString(const ON_Object& o)
{
    ON_wString w;
    if (!o.GetUserString(kPolygroupsKey, w) || w.IsEmpty()) return {};
    const ON_String s(w);
    return std::string(s.Array() ? s.Array() : "");
}

std::vector<const ON_SubDFace*> facesById(const ON_SubD& s)
{
    std::vector<const ON_SubDFace*> fs;
    ON_SubDFaceIterator it(s);
    for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) fs.push_back(f);
    std::sort(fs.begin(), fs.end(), [](const ON_SubDFace* a, const ON_SubDFace* b) { return a->m_id < b->m_id; });
    return fs;
}

ON_3dVector netNormalOf(const ON_SubDFace* f)
{
    ON_3dVector n(0, 0, 0);
    const unsigned c = f->EdgeCount();
    for (unsigned i = 0; i < c; ++i) {
        const ON_3dPoint a = f->Vertex(i)->ControlNetPoint(), b = f->Vertex((i + 1) % c)->ControlNetPoint();
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

std::vector<ON_3dVector> meshFaceNormals(const ON_Mesh& m)
{
    std::vector<ON_3dVector> n(size_t(m.m_F.Count()));
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        ON_3dVector v = ON_CrossProduct(m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[F.IsQuad() ? 3 : 1]) - m.Vertex(F.vi[F.IsQuad() ? 1 : 0]));
        if (!F.IsQuad()) v = ON_CrossProduct(m.Vertex(F.vi[1]) - m.Vertex(F.vi[0]), m.Vertex(F.vi[2]) - m.Vertex(F.vi[0]));
        v.Unitize();
        n[size_t(f)] = v;
    }
    return n;
}

// Faces joined across edges (by the points' places, so unwelded meshes join too) where `joins` says.
std::vector<int> meshGroupsJoined(const ON_Mesh& m0, const std::function<bool(int, int)>& joins)
{
    ON_Mesh m(m0);
    const ON_MeshTopology& top = m.Topology();
    UF uf(size_t(m.m_F.Count()));
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        for (int i = 1; i < E.m_topf_count; ++i)
            if (joins(E.m_topfi[0], E.m_topfi[i])) uf.join(E.m_topfi[0], E.m_topfi[i]);
    }
    std::vector<int> g(size_t(m.m_F.Count()));
    for (int f = 0; f < m.m_F.Count(); ++f) g[size_t(f)] = uf.find(f);
    renumberPolygroups(g);
    return g;
}

std::map<unsigned, int> subdGroupsJoined(const ON_SubD& s, const std::function<bool(const ON_SubDFace*, const ON_SubDFace*)>& joins)
{
    const auto fs = facesById(s);
    std::map<unsigned, int> index;
    for (size_t i = 0; i < fs.size(); ++i) index[fs[i]->m_id] = int(i);
    UF uf(fs.size());
    ON_SubDEdgeIterator eit(s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        if (e->FaceCount() != 2 || !e->Face(0) || !e->Face(1)) continue;
        if (joins(e->Face(0), e->Face(1))) uf.join(index[e->Face(0)->m_id], index[e->Face(1)->m_id]);
    }
    std::vector<int> g(fs.size());
    for (size_t i = 0; i < fs.size(); ++i) g[i] = uf.find(int(i));
    renumberPolygroups(g);
    std::map<unsigned, int> out;
    for (size_t i = 0; i < fs.size(); ++i) out[fs[i]->m_id] = g[i];
    return out;
}

}  // namespace

ON_Color polygroupColour(int g)
{
    // Hues round the circle by the golden angle; two lightnesses alternating.
    const double hue = std::fmod(0.11 + 0.618033988749895 * double(std::max(0, g)), 1.0) * 6.0;
    const double s = 0.55, v = (g % 2) ? 0.82 : 0.95;
    const int i = int(hue) % 6;
    const double f = hue - std::floor(hue);
    const double p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    double r = v, gg = t, b = p;
    switch (i) {
    case 1: r = q, gg = v, b = p; break;
    case 2: r = p, gg = v, b = t; break;
    case 3: r = p, gg = q, b = v; break;
    case 4: r = t, gg = p, b = v; break;
    case 5: r = v, gg = p, b = q; break;
    default: break;
    }
    return ON_Color(int(std::lround(r * 255)), int(std::lround(gg * 255)), int(std::lround(b * 255)));
}

std::string encodePolygroups(const std::vector<int>& groups)
{
    std::string out;
    for (size_t i = 0; i < groups.size();) {
        size_t j = i;
        while (j < groups.size() && groups[j] == groups[i]) ++j;
        if (!out.empty()) out += ',';
        out += std::to_string(groups[i]) + '*' + std::to_string(j - i);
        i = j;
    }
    return out;
}

std::vector<int> decodePolygroups(const std::string& text)
{
    std::vector<int> out;
    size_t i = 0;
    while (i < text.size()) {
        const size_t comma = text.find(',', i);
        const std::string run = text.substr(i, comma == std::string::npos ? std::string::npos : comma - i);
        const size_t star = run.find('*');
        if (star == std::string::npos) return {};
        try {
            const int g = std::stoi(run.substr(0, star));
            const long n = std::stol(run.substr(star + 1));
            if (n <= 0 || n > 100000000) return {};
            out.insert(out.end(), size_t(n), g);
        } catch (...) {
            return {};
        }
        if (comma == std::string::npos) break;
        i = comma + 1;
    }
    return out;
}

std::vector<int> meshPolygroups(const ON_Mesh& m)
{
    auto g = decodePolygroups(userString(m));
    if (g.size() != size_t(m.m_F.Count())) return {};
    return g;
}

void setMeshPolygroups(ON_Mesh& m, const std::vector<int>& groups)
{
    if (groups.empty() || groups.size() != size_t(m.m_F.Count())) {
        m.SetUserString(kPolygroupsKey, nullptr);
        return;
    }
    m.SetUserString(kPolygroupsKey, ON_wString(encodePolygroups(groups).c_str()));
}

std::map<unsigned, int> subdPolygroups(const ON_SubD& s)
{
    const auto fs = facesById(s);
    std::map<unsigned, int> out;
    const auto g = decodePolygroups(userString(s));
    if (g.size() == fs.size() && !g.empty()) {
        for (size_t i = 0; i < fs.size(); ++i) out[fs[i]->m_id] = g[i];
        return out;
    }
    // From the faces' colours (a file from elsewhere): one group a colour.
    std::map<unsigned, int> byColour;
    bool any = false;
    for (const ON_SubDFace* f : fs) {
        const ON_Color c = f->PerFaceColor();
        any = any || c != ON_Color::UnsetColor;
        const unsigned k = c == ON_Color::UnsetColor ? 0xffffffffu : unsigned(c);
        auto it = byColour.find(k);
        if (it == byColour.end()) it = byColour.emplace(k, int(byColour.size())).first;
        out[f->m_id] = it->second;
    }
    if (!any) return {};
    return out;
}

void setSubDPolygroups(ON_SubD& s, const std::map<unsigned, int>& groups)
{
    const auto fs = facesById(s);
    if (groups.empty()) {
        s.SetUserString(kPolygroupsKey, nullptr);
        s.ClearPerFaceColors();
        return;
    }
    std::vector<int> g;
    for (const ON_SubDFace* f : fs) {
        auto it = groups.find(f->m_id);
        g.push_back(it == groups.end() ? 0 : it->second);
    }
    s.SetUserString(kPolygroupsKey, ON_wString(encodePolygroups(g).c_str()));
    for (size_t i = 0; i < fs.size(); ++i) const_cast<ON_SubDFace*>(fs[i])->SetPerFaceColor(polygroupColour(g[i]));
}

std::vector<int> meshGroupsByAngle(const ON_Mesh& m, double degrees)
{
    const auto n = meshFaceNormals(m);
    const double c = std::cos(degrees * ON_PI / 180);
    return meshGroupsJoined(m, [&](int a, int b) { return n[size_t(a)] * n[size_t(b)] >= c; });
}

std::map<unsigned, int> subdGroupsByAngle(const ON_SubD& s, double degrees)
{
    const double c = std::cos(degrees * ON_PI / 180);
    return subdGroupsJoined(s, [&](const ON_SubDFace* a, const ON_SubDFace* b) { return netNormalOf(a) * netNormalOf(b) >= c; });
}

std::vector<int> meshGroupsByConnection(const ON_Mesh& m)
{
    return meshGroupsJoined(m, [](int, int) { return true; });
}

std::map<unsigned, int> subdGroupsByConnection(const ON_SubD& s)
{
    return subdGroupsJoined(s, [](const ON_SubDFace*, const ON_SubDFace*) { return true; });
}

void renumberPolygroups(std::vector<int>& groups)
{
    std::map<int, int> to;
    for (int& g : groups) {
        auto it = to.find(g);
        if (it == to.end()) it = to.emplace(g, int(to.size())).first;
        g = it->second;
    }
}

int polygroupCount(const std::vector<int>& groups)
{
    return int(std::set<int>(groups.begin(), groups.end()).size());
}

std::vector<std::vector<ON_3dPoint>> polygroupBorders(const ON_Geometry& geom)
{
    std::vector<std::vector<ON_3dPoint>> out;
    if (const auto* m0 = ON_Mesh::Cast(&geom)) {
        const auto g = meshPolygroups(*m0);
        if (g.empty()) return out;
        ON_Mesh m(*m0);
        const ON_MeshTopology& top = m.Topology();
        // Border edges between top vertices, chained.
        std::map<int, std::vector<int>> nb;
        std::set<std::pair<int, int>> segs;
        for (int e = 0; e < top.m_tope.Count(); ++e) {
            const ON_MeshTopologyEdge& E = top.m_tope[e];
            bool border = false;
            for (int i = 1; i < E.m_topf_count; ++i) border = border || g[size_t(E.m_topfi[i])] != g[size_t(E.m_topfi[0])];
            if (!border) continue;
            int a = E.m_topvi[0], b = E.m_topvi[1];
            if (a > b) std::swap(a, b);
            segs.insert({a, b});
            nb[a].push_back(b);
            nb[b].push_back(a);
        }
        auto pos = [&](int tv) { return ON_3dPoint(m.m_V[top.m_topv[tv].m_vi[0]]); };
        std::set<std::pair<int, int>> used;
        auto walk = [&](int start, int next) {
            std::vector<ON_3dPoint> line{pos(start)};
            int prev = start, cur = next;
            for (;;) {
                used.insert({std::min(prev, cur), std::max(prev, cur)});
                line.push_back(pos(cur));
                if (nb[cur].size() != 2 || cur == start) break;
                const int nx = nb[cur][0] == prev ? nb[cur][1] : nb[cur][0];
                if (used.count({std::min(cur, nx), std::max(cur, nx)})) break;
                prev = cur, cur = nx;
            }
            out.push_back(std::move(line));
        };
        // From the ends and junctions first, then the closed loops.
        for (const auto& [v, ns] : nb)
            if (ns.size() != 2)
                for (int w : ns)
                    if (!used.count({std::min(v, w), std::max(v, w)})) walk(v, w);
        for (const auto& [a, b] : segs)
            if (!used.count({a, b})) walk(a, b);
        return out;
    }
    if (const auto* s = ON_SubD::Cast(&geom)) {
        const auto g = subdPolygroups(*s);
        if (g.empty()) return out;
        std::set<unsigned> borderEdges;
        ON_SubDEdgeIterator eit(*s);
        for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge())
            if (e->FaceCount() == 2 && e->Face(0) && e->Face(1) && g.at(e->Face(0)->m_id) != g.at(e->Face(1)->m_id))
                borderEdges.insert(e->m_id);
        if (borderEdges.empty()) return out;
        const auto shown = cachedSubDShown(std::make_shared<ON_SubD>(*s));
        if (!shown) return out;
        for (size_t i = 0; i < shown->wire.size() && i < shown->wireOwner.size(); ++i)
            if (borderEdges.count(shown->wireOwner[i])) out.push_back(shown->wire[i]);
    }
    return out;
}

std::unique_ptr<ON_SubD> subdGroupsToCreases(const ON_SubD& s0, int* count)
{
    const auto g = subdPolygroups(s0);
    if (g.empty()) return nullptr;
    auto s = std::make_unique<ON_SubD>(s0);
    ON_SimpleArray<ON_SubDComponentPtr> list;
    ON_SubDEdgeIterator eit(*s);
    for (const ON_SubDEdge* e = eit.FirstEdge(); e; e = eit.NextEdge()) {
        if (e->FaceCount() != 2 || !e->Face(0) || !e->Face(1) || e->IsCrease()) continue;
        auto a = g.find(e->Face(0)->m_id), b = g.find(e->Face(1)->m_id);
        if (a != g.end() && b != g.end() && a->second != b->second) list.Append(ON_SubDComponentPtr::Create(e));
    }
    if (count) *count = list.Count();
    if (list.Count()) s->SetEdgeTags(list, ON_SubDEdgeTag::Crease);
    // Where three or more creases meet, a corner.
    ON_SimpleArray<ON_SubDComponentPtr> corners;
    ON_SubDVertexIterator vit(*s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) {
        unsigned creases = 0;
        for (unsigned i = 0; i < v->EdgeCount(); ++i) creases += v->Edge(i) && v->Edge(i)->IsCrease() ? 1 : 0;
        if (creases >= 3 && !v->IsCorner()) corners.Append(ON_SubDComponentPtr::Create(v));
    }
    if (corners.Count()) s->SetVertexTags(corners.Array(), size_t(corners.Count()), ON_SubDVertexTag::Corner);
    s->UpdateAllTagsAndSectorCoefficients(true);
    s->ClearEvaluationCache();
    return s;
}

std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>> polygroupColourPieces(
    const std::shared_ptr<const ON_Geometry>& g)
{
    using Pieces = std::vector<std::pair<ON_Color, std::shared_ptr<const ON_Geometry>>>;
    if (!g) return {};
    const auto* mesh = ON_Mesh::Cast(g.get());
    const auto* subd = ON_SubD::Cast(g.get());
    if (!mesh && !subd) return {};
    static std::mutex lock;
    static std::list<std::pair<std::weak_ptr<const ON_Geometry>, Pieces>> cache;
    {
        std::lock_guard<std::mutex> l(lock);
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (!it->first.expired() && it->first.lock() == g) return it->second;
    }
    // Batch 20 (docs/commands/blocks_layers_more.md, SetPerFaceColorByFacePack): a SubD's own face colours are shown too
    // (face packs, a file from Rhino), not only its polygroups.
    ON_wString probe;
    if ((!g->GetUserString(kPolygroupsKey, probe) || probe.IsEmpty()) && !(subd && subd->HasPerFaceColors())) return {};
    Pieces out;
    if (mesh) {
        const auto groups = meshPolygroups(*mesh);
        if (groups.empty()) return {};
        std::map<int, std::shared_ptr<ON_Mesh>> by;
        for (int f = 0; f < mesh->m_F.Count(); ++f) {
            auto& m = by[groups[size_t(f)]];
            if (!m) {
                m = std::make_shared<ON_Mesh>();
                m->m_V = mesh->m_V;
                if (mesh->HasVertexNormals()) m->m_N = mesh->m_N;
            }
            m->m_F.Append(mesh->m_F[f]);
        }
        for (auto& [k, m] : by) {
            m->Compact();
            if (!m->HasVertexNormals()) m->ComputeVertexNormals();
            out.push_back({polygroupColour(k), m});
        }
    } else {
        const auto shown = cachedSubDShown(g);
        if (!shown) return {};
        std::map<unsigned, ON_Color> colourOf;
        ON_SubDFaceIterator it(*subd);
        for (const ON_SubDFace* f = it.FirstFace(); f; f = it.NextFace()) colourOf[f->m_id] = f->PerFaceColor();
        std::map<unsigned, std::shared_ptr<ON_Mesh>> by;
        std::map<unsigned, ON_Color> pieceColour;
        const ON_Mesh& sm = shown->mesh;
        for (int f = 0; f < sm.m_F.Count() && size_t(f) < shown->faceOwner.size(); ++f) {
            const ON_Color c = colourOf.count(shown->faceOwner[size_t(f)]) ? colourOf[shown->faceOwner[size_t(f)]] : ON_Color::UnsetColor;
            const unsigned k = unsigned(c);
            auto& m = by[k];
            if (!m) {
                m = std::make_shared<ON_Mesh>();
                m->m_V = sm.m_V;
                if (sm.HasVertexNormals()) m->m_N = sm.m_N;
                pieceColour[k] = c;
            }
            m->m_F.Append(sm.m_F[f]);
        }
        for (auto& [k, m] : by) {
            m->Compact();
            if (!m->HasVertexNormals()) m->ComputeVertexNormals();
            out.push_back({pieceColour[k], m});
        }
    }
    std::lock_guard<std::mutex> l(lock);
    cache.push_front({g, out});
    while (cache.size() > 48) cache.pop_back();
    return out;
}

}  // namespace dn
