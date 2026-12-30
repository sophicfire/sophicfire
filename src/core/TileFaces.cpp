// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// TileFaces: cages, cells, the morph, the tiling and the tile library (TileFaces.h; docs/commands/subd_nodes_tiles.md).
#include "core/SupportFolder.h"
#include "core/TileFaces.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <set>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <unordered_map>

#include "core/SubDNet.h"
#include "core/Tr.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

namespace {

ON_3dVector newell(const std::vector<ON_3dPoint>& p, const std::vector<int>& f)
{
    ON_3dVector n(0, 0, 0);
    for (size_t k = 0; k < f.size(); ++k) {
        const ON_3dPoint& a = p[size_t(f[k])];
        const ON_3dPoint& b = p[size_t(f[(k + 1) % f.size()])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;  // twice the area along the normal
}

std::vector<const ON_SubDVertex*> subdVerticesById(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator it(s);
    for (const ON_SubDVertex* v = it.FirstVertex(); v; v = it.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](const ON_SubDVertex* a, const ON_SubDVertex* b) { return a->m_id < b->m_id; });
    return out;
}

}  // namespace

// ---------------------------------------------------------------- cages

void tileCageNormals(TileCage& c)
{
    c.normals.assign(c.pts.size(), ON_3dVector(0, 0, 0));
    for (const auto& f : c.faces) {
        const ON_3dVector n = newell(c.pts, f);
        for (int i : f)
            if (i >= 0 && size_t(i) < c.pts.size()) c.normals[size_t(i)] += n;
    }
    for (ON_3dVector& n : c.normals)
        if (!n.Unitize()) n = ON_3dVector::ZAxis;
}

TileCage tileCageOfSubD(const ON_SubD& s, bool smooth)
{
    const SubDNet net = subdNet(s);
    TileCage c;
    c.pts = net.pts;
    c.faces = net.faces;
    tileCageNormals(c);
    if (!smooth) return c;
    // The limit surface's points and normals, in the net's order (vertex ids).
    const auto vs = subdVerticesById(s);
    if (vs.size() != c.pts.size()) return c;
    for (size_t i = 0; i < vs.size(); ++i) {
        const ON_SubDVertex* v = vs[i];
        const ON_3dPoint p = v->SurfacePoint();
        if (p.IsValid()) c.pts[i] = p;
        ON_3dVector n(0, 0, 0);
        for (unsigned k = 0; k < v->m_face_count; ++k)
            if (const ON_SubDFace* f = v->Face(k)) {
                ON_3dVector fn = v->SurfaceNormal(f, true);
                if (fn.IsValid() && !fn.IsZero()) n += fn;
            }
        // Keep the side the net's faces point to.
        if (n.Unitize()) c.normals[i] = n * c.normals[i] < 0 ? -n : n;
    }
    return c;
}

TileCage tileCageOfMesh(const ON_Mesh& m)
{
    TileCage c;
    const ON_MeshTopology& top = m.Topology();
    if (!top.IsValid()) return c;
    c.pts.reserve(size_t(top.m_topv.Count()));
    for (int i = 0; i < top.m_topv.Count(); ++i) {
        const ON_MeshTopologyVertex& tv = top.m_topv[i];
        c.pts.push_back(tv.m_v_count > 0 ? ON_3dPoint(m.m_V[tv.m_vi[0]]) : ON_3dPoint::Origin);
    }
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        std::vector<int> loop;
        for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) {
            const int t = top.m_topv_map[f.vi[k]];
            if (loop.empty() || (loop.back() != t && !(k == 3 && loop.front() == t))) loop.push_back(t);
        }
        if (loop.size() >= 3) c.faces.push_back(loop);
    }
    tileCageNormals(c);
    return c;
}

// ---------------------------------------------------------------- cells

ON_3dPoint tileMorph(const TileCell& cell, const ON_3dPoint& p)
{
    const double u = p.x, v = p.y, w = p.z;
    const auto& c = cell.c;
    auto bilinear = [&](int o) {
        return (1 - u) * (1 - v) * c[size_t(o)] + u * (1 - v) * c[size_t(o + 1)] + u * v * c[size_t(o + 2)] + (1 - u) * v * c[size_t(o + 3)];
    };
    const ON_3dPoint floor = bilinear(0), roof = bilinear(4);
    return (1 - w) * floor + w * roof;
}

namespace {

// A face's corners in the order the unit takes them: turned, mirrored, a triangle's third corner twice.
std::vector<int> faceOrder(const std::vector<int>& face, int quarterTurns, bool mirror)
{
    std::vector<int> f = face;
    const int n = int(f.size());
    if (mirror) std::reverse(f.begin() + 1, f.end());  // same start, the other way round
    const int turn = n > 0 ? ((quarterTurns % n) + n) % n : 0;
    std::rotate(f.begin(), f.begin() + turn, f.end());
    if (f.size() == 3) f.push_back(f[2]);  // a triangle: its third corner takes the unit's whole v = 1 side
    return f;
}

TileCell cellOf(const TileCage& cage, const std::vector<int>& f, double offset, double thickness)
{
    TileCell cell;
    for (size_t k = 0; k < 4; ++k) {
        const ON_3dPoint& p = cage.pts[size_t(f[k])];
        const ON_3dVector& nn = cage.normals[size_t(f[k])];
        cell.c[k] = p + offset * nn;
        cell.c[k + 4] = p + (offset + thickness) * nn;
    }
    return cell;
}

}  // namespace

TileCell tileCell(const TileCage& cage, const std::vector<int>& face, int quarterTurns, bool mirror, double offset, double thickness)
{
    return cellOf(cage, faceOrder(face, quarterTurns, mirror), offset, thickness);
}

// ---------------------------------------------------------------- tiling

namespace {

std::map<std::pair<int, int>, std::vector<int>> facesByEdge(const TileCage& cage)
{
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (size_t f = 0; f < cage.faces.size(); ++f) {
        const auto& loop = cage.faces[f];
        for (size_t k = 0; k < loop.size(); ++k) byEdge[SubDNet::key(loop[k], loop[(k + 1) % loop.size()])].push_back(int(f));
    }
    return byEdge;
}

// Each quad's start corner chosen so that its sides run on from its neighbours' (side s of one face meets side s + 2
// of the next): a walk across the cage, first come first served where the cage does not allow it all round.
std::vector<int> alignedTurns(const TileCage& cage, const std::map<std::pair<int, int>, std::vector<int>>& byEdge)
{
    const size_t nf = cage.faces.size();
    std::vector<int> turn(nf, -1);
    auto sideOf = [&](size_t f, int a, int b) {  // the loop index k of the side a -> b of face f, or -1
        const auto& L = cage.faces[f];
        for (size_t k = 0; k < L.size(); ++k)
            if (L[k] == a && L[(k + 1) % L.size()] == b) return int(k);
        return -1;
    };
    for (size_t s = 0; s < nf; ++s) {
        if (turn[s] >= 0) continue;
        turn[s] = 0;
        if (cage.faces[s].size() != 4) continue;
        std::deque<size_t> q{s};
        while (!q.empty()) {
            const size_t f = q.front();
            q.pop_front();
            const auto& L = cage.faces[f];
            for (int i = 0; i < 4; ++i) {
                const int a = L[size_t(i)], b = L[size_t((i + 1) % 4)];
                const auto it = byEdge.find(SubDNet::key(a, b));
                if (it == byEdge.end() || it->second.size() != 2) continue;
                const size_t g = size_t(it->second[0] == int(f) ? it->second[1] : it->second[0]);
                if (turn[g] >= 0 || cage.faces[g].size() != 4) continue;
                const int j = sideOf(g, b, a);
                if (j < 0) continue;  // the faces do not run the same way round
                turn[g] = ((j - i + turn[f] - 2) % 4 + 8) % 4;
                q.push_back(g);
            }
        }
    }
    for (int& t : turn) t = std::max(t, 0);
    return turn;
}

}  // namespace

std::vector<char> tileAlternation(const TileCage& cage)
{
    const size_t nf = cage.faces.size();
    const auto byEdge = facesByEdge(cage);
    std::vector<std::vector<int>> next(nf);
    for (const auto& [e, fs] : byEdge)
        for (int a : fs)
            for (int b : fs)
                if (a != b) next[size_t(a)].push_back(b);
    std::vector<char> mark(nf, -1);
    for (size_t s = 0; s < nf; ++s) {
        if (mark[s] >= 0) continue;
        mark[s] = 0;
        std::deque<int> q{int(s)};
        while (!q.empty()) {
            const int f = q.front();
            q.pop_front();
            for (int g : next[size_t(f)])
                if (mark[size_t(g)] < 0) {
                    mark[size_t(g)] = char(1 - mark[size_t(f)]);
                    q.push_back(g);
                }
        }
    }
    return mark;
}

TileCage tileSplitQuads(const TileCage& cage)
{
    TileCage out;
    out.pts = cage.pts;
    std::map<std::pair<int, int>, int> mids;
    auto mid = [&](int a, int b) {
        const auto k = SubDNet::key(a, b);
        if (auto it = mids.find(k); it != mids.end()) return it->second;
        out.pts.push_back((cage.pts[size_t(a)] + cage.pts[size_t(b)]) / 2);
        return mids[k] = int(out.pts.size() - 1);
    };
    for (const auto& f : cage.faces) {
        const size_t n = f.size();
        if (n < 3) continue;
        ON_3dPoint c(0, 0, 0);
        for (int i : f) c += cage.pts[size_t(i)];
        out.pts.push_back(c / double(n));
        const int ci = int(out.pts.size() - 1);
        for (size_t k = 0; k < n; ++k) {
            const int prev = f[(k + n - 1) % n], here = f[k], next = f[(k + 1) % n];
            out.faces.push_back({here, mid(here, next), ci, mid(prev, here)});
        }
    }
    tileCageNormals(out);
    // The original points keep the normals they had (a SubD's limit normals).
    for (size_t i = 0; i < cage.normals.size() && i < out.normals.size(); ++i) out.normals[i] = cage.normals[i];
    return out;
}

TileResult tileFaces(const TileCage& cageIn, const ON_Mesh& unit, const TileOptions& o)
{
    TileResult r;
    if (unit.m_V.Count() == 0 || unit.m_F.Count() == 0) return r;
    const TileCage split = o.splitQuads ? tileSplitQuads(cageIn) : TileCage();
    const TileCage& cage = o.splitQuads ? split : cageIn;
    const auto byEdge = facesByEdge(cage);
    const std::vector<char> alt = (o.rotateAlternate || o.flipAlternate) ? tileAlternation(cage) : std::vector<char>(cage.faces.size(), 0);
    const std::vector<int> aligned = o.align ? alignedTurns(cage, byEdge) : std::vector<int>(cage.faces.size(), 0);
    const int baseTurns = ((o.rotate / 90) % 4 + 4) % 4;
    // The caps of the unit's four cuts, for sides on the cage's open border.
    std::array<ON_Mesh, 4> caps;
    if (o.caps)
        for (int s = 0; s < 4; ++s) caps[size_t(s)] = tileCap(unit, s);
    unsigned rng = o.seed * 2654435761u + 12345u;
    auto random4 = [&rng] {
        rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5;
        return int(rng % 4u);
    };
    ON_Mesh& m = r.mesh;
    auto place = [&](const ON_Mesh& piece, const TileCell& cell, bool reverse) {
        const int base = m.m_V.Count();
        for (int k = 0; k < piece.m_V.Count(); ++k) m.m_V.Append(ON_3fPoint(tileMorph(cell, ON_3dPoint(piece.m_V[k]))));
        for (int k = 0; k < piece.m_F.Count(); ++k) {
            const ON_MeshFace& uf = piece.m_F[k];
            ON_MeshFace f;
            const int a = uf.vi[0], b = uf.vi[1], c = uf.vi[2], d = uf.vi[3];
            if (!reverse) f.vi[0] = base + a, f.vi[1] = base + b, f.vi[2] = base + c, f.vi[3] = base + d;
            else if (uf.IsQuad()) f.vi[0] = base + d, f.vi[1] = base + c, f.vi[2] = base + b, f.vi[3] = base + a;
            else f.vi[0] = base + c, f.vi[1] = base + b, f.vi[2] = base + a, f.vi[3] = base + a;
            m.m_F.Append(f);
        }
    };
    for (size_t fi = 0; fi < cage.faces.size(); ++fi) {
        const auto& face = cage.faces[fi];
        if (face.size() != 4 && !(face.size() == 3 && o.triangles)) {
            ++r.skipped;
            continue;
        }
        const bool other = alt[fi] > 0;
        const int turns = aligned[fi] + baseTurns + (o.rotateAlternate && other ? 1 : 0) + (o.randomRotate ? random4() : 0);
        const bool mirror = o.flipAlternate && other;
        const std::vector<int> order = faceOrder(face, turns, mirror);
        const TileCell cell = cellOf(cage, order, o.offset, o.thickness);
        // A mirror image (or a roof below the floor) turns the unit's faces inside out: turned back.
        const bool reverse = mirror != (o.thickness < 0);
        place(unit, cell, reverse);
        if (o.caps)
            for (int s = 0; s < 4; ++s) {
                const int a = order[size_t(s)], b = order[size_t((s + 1) % 4)];
                if (a == b || caps[size_t(s)].m_F.Count() == 0) continue;
                const auto it = byEdge.find(SubDNet::key(a, b));
                if (it != byEdge.end() && it->second.size() > 1) continue;
                place(caps[size_t(s)], cell, reverse);
                ++r.capped;
            }
        ++r.tiles;
    }
    if (o.weld && m.m_V.Count()) {
        ON_BoundingBox bb;
        for (const ON_3dPoint& p : cage.pts) bb.Set(p, true);
        const double diag = bb.IsValid() ? bb.Diagonal().Length() : 1.0;
        r.welded = weldMeshPoints(m, std::max(1e-9, diag * 1e-6));
    }
    if (o.level > 0) m = tileCatmullClark(m, std::min(o.level, 4));
    m.ComputeVertexNormals();
    m.Compact();
    return r;
}

// ---------------------------------------------------------------- Catmull-Clark

ON_Mesh tileCatmullClark(const ON_Mesh& in, int levels)
{
    ON_Mesh cur = in;
    for (int L = 0; L < levels; ++L) {
        const int nv = cur.m_V.Count(), nf = cur.m_F.Count();
        if (nf == 0) break;
        std::vector<ON_3dPoint> P(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) P[size_t(i)] = ON_3dPoint(cur.m_V[i]);
        std::vector<std::vector<int>> F(static_cast<size_t>(nf));
        for (int i = 0; i < nf; ++i) {
            const ON_MeshFace& f = cur.m_F[i];
            F[size_t(i)] = f.IsQuad() ? std::vector<int>{f.vi[0], f.vi[1], f.vi[2], f.vi[3]} : std::vector<int>{f.vi[0], f.vi[1], f.vi[2]};
        }
        // Edges and their faces (a hash of the two point numbers).
        std::unordered_map<long long, int> edgeIndex;
        edgeIndex.reserve(size_t(nf) * 2);
        std::vector<std::pair<int, int>> edges;
        std::vector<std::array<int, 3>> edgeFaces;  // up to two faces, [2] the count
        std::vector<std::array<int, 4>> faceEdges(static_cast<size_t>(nf));
        for (int fi = 0; fi < nf; ++fi) {
            const auto& L0 = F[size_t(fi)];
            for (size_t k = 0; k < L0.size(); ++k) {
                const auto key = SubDNet::key(L0[k], L0[(k + 1) % L0.size()]);
                const long long h = (long long)key.first * 0x100000000LL + key.second;
                auto it = edgeIndex.find(h);
                int e;
                if (it == edgeIndex.end()) {
                    e = int(edges.size());
                    edgeIndex.emplace(h, e);
                    edges.push_back(key);
                    edgeFaces.push_back({fi, -1, 0});
                } else {
                    e = it->second;
                    if (edgeFaces[size_t(e)][2] == 1) edgeFaces[size_t(e)][1] = fi;
                }
                ++edgeFaces[size_t(e)][2];
                faceEdges[size_t(fi)][k] = e;
            }
        }
        std::vector<ON_3dPoint> facePt(static_cast<size_t>(nf));
        for (int fi = 0; fi < nf; ++fi) {
            ON_3dPoint c(0, 0, 0);
            for (int i : F[size_t(fi)]) c += P[size_t(i)];
            facePt[size_t(fi)] = c / double(F[size_t(fi)].size());
        }
        const size_t ne = edges.size();
        std::vector<ON_3dPoint> edgePt(ne);
        std::vector<char> crease(ne, 0);
        for (size_t e = 0; e < ne; ++e) {
            const ON_3dPoint a = P[size_t(edges[e].first)], b = P[size_t(edges[e].second)];
            if (edgeFaces[e][2] == 2) edgePt[e] = (a + b + facePt[size_t(edgeFaces[e][0])] + facePt[size_t(edgeFaces[e][1])]) / 4;
            else {
                edgePt[e] = (a + b) / 2;
                crease[e] = 1;
            }
        }
        // Vertex points.
        std::vector<int> valence(static_cast<size_t>(nv), 0), nCrease(static_cast<size_t>(nv), 0), nFaces(static_cast<size_t>(nv), 0);
        std::vector<ON_3dPoint> sumR(static_cast<size_t>(nv), ON_3dPoint(0, 0, 0)), sumF(static_cast<size_t>(nv), ON_3dPoint(0, 0, 0)),
            sumC(static_cast<size_t>(nv), ON_3dPoint(0, 0, 0));
        for (size_t e = 0; e < ne; ++e) {
            const int a = edges[e].first, b = edges[e].second;
            const ON_3dPoint mid = (P[size_t(a)] + P[size_t(b)]) / 2;
            for (int i : {a, b}) {
                ++valence[size_t(i)];
                sumR[size_t(i)] += mid;
                if (crease[e]) {
                    ++nCrease[size_t(i)];
                    sumC[size_t(i)] += P[size_t(i == a ? b : a)];
                }
            }
        }
        for (int fi = 0; fi < nf; ++fi)
            for (int i : F[size_t(fi)]) {
                ++nFaces[size_t(i)];
                sumF[size_t(i)] += facePt[size_t(fi)];
            }
        std::vector<ON_3dPoint> vertPt(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) {
            const ON_3dPoint& p = P[size_t(i)];
            const int k = valence[size_t(i)];
            if (k == 0) vertPt[size_t(i)] = p;
            else if (nCrease[size_t(i)] == 2) vertPt[size_t(i)] = (6 * p + sumC[size_t(i)]) / 8;
            else if (nCrease[size_t(i)] > 0) vertPt[size_t(i)] = p;  // a corner, or an odd crease end
            else {
                const ON_3dPoint Fa = sumF[size_t(i)] / double(nFaces[size_t(i)]);
                const ON_3dPoint Ra = sumR[size_t(i)] / double(k);
                vertPt[size_t(i)] = (Fa + 2 * Ra + (k - 3) * p) / double(k);
            }
        }
        ON_Mesh next;
        next.m_V.Reserve(int(size_t(nv) + ne + size_t(nf)));
        for (const auto& p : vertPt) next.m_V.Append(ON_3fPoint(p));
        for (const auto& p : edgePt) next.m_V.Append(ON_3fPoint(p));
        for (const auto& p : facePt) next.m_V.Append(ON_3fPoint(p));
        const int eBase = nv, fBase = nv + int(ne);
        next.m_F.Reserve(nf * 4);
        for (int fi = 0; fi < nf; ++fi) {
            const auto& L0 = F[size_t(fi)];
            const size_t n = L0.size();
            for (size_t k = 0; k < n; ++k) {
                ON_MeshFace q;
                q.vi[0] = L0[k];
                q.vi[1] = eBase + faceEdges[size_t(fi)][k];
                q.vi[2] = fBase + fi;
                q.vi[3] = eBase + faceEdges[size_t(fi)][(k + n - 1) % n];
                next.m_F.Append(q);
            }
        }
        cur = std::move(next);
    }
    cur.ComputeVertexNormals();
    return cur;
}

// ---------------------------------------------------------------- seams, caps and checks

namespace {

constexpr double kSideTol = 1e-5;

bool onSide(const ON_3dPoint& p, int s)
{
    switch (s) {
    case 0: return std::fabs(p.y) < kSideTol;
    case 1: return std::fabs(p.x - 1) < kSideTol;
    case 2: return std::fabs(p.y - 1) < kSideTol;
    default: return std::fabs(p.x) < kSideTol;
    }
}
// (t, w) of a point on side s.
ON_2dPoint sideTW(const ON_3dPoint& p, int s)
{
    switch (s) {
    case 0: return ON_2dPoint(p.x, p.z);
    case 1: return ON_2dPoint(p.y, p.z);
    case 2: return ON_2dPoint(1 - p.x, p.z);
    default: return ON_2dPoint(1 - p.y, p.z);
    }
}
ON_3dVector sideOut(int s)
{
    switch (s) {
    case 0: return ON_3dVector(0, -1, 0);
    case 1: return ON_3dVector(1, 0, 0);
    case 2: return ON_3dVector(0, 1, 0);
    default: return ON_3dVector(-1, 0, 0);
    }
}

// The unit's open edges (used by one face), as directed edges a -> b the way their face runs.
std::vector<std::pair<int, int>> openEdges(const ON_Mesh& m)
{
    std::map<std::pair<int, int>, int> count;
    std::vector<std::pair<int, int>> dir;
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const int n = f.IsQuad() ? 4 : 3;
        for (int k = 0; k < n; ++k) {
            const int a = f.vi[k], b = f.vi[(k + 1) % n];
            if (a == b) continue;
            ++count[SubDNet::key(a, b)];
            dir.emplace_back(a, b);
        }
    }
    std::vector<std::pair<int, int>> out;
    for (const auto& e : dir)
        if (count[SubDNet::key(e.first, e.second)] == 1) out.push_back(e);
    return out;
}

// The unit's points joined where they coincide (a unit's own seams), so its open edges are real ones.
ON_Mesh weldedCopy(const ON_Mesh& unit)
{
    ON_Mesh m = unit;
    weldMeshPoints(m, 1e-6);
    return m;
}

using TW = std::vector<ON_2dPoint>;
TW sorted(TW v)
{
    std::sort(v.begin(), v.end(), [](const ON_2dPoint& a, const ON_2dPoint& b) {
        if (std::fabs(a.x - b.x) > 1e-5) return a.x < b.x;
        return a.y < b.y;
    });
    return v;
}
bool sameSet(const TW& a, const TW& b)
{
    if (a.size() != b.size()) return false;
    const TW sa = sorted(a), sb = sorted(b);
    for (size_t i = 0; i < sa.size(); ++i)
        if (sa[i].DistanceTo(sb[i]) > 1e-4) return false;
    return true;
}
TW mirrored(const TW& a)
{
    TW o;
    for (const auto& p : a) o.emplace_back(1 - p.x, p.y);
    return o;
}

const char* sideWords(int s)
{
    static const char* w[] = {QT_TRANSLATE_NOOP("DNURBS", "the y = 0 side"), QT_TRANSLATE_NOOP("DNURBS", "the x = 1 side"),
                              QT_TRANSLATE_NOOP("DNURBS", "the y = 1 side"), QT_TRANSLATE_NOOP("DNURBS", "the x = 0 side")};
    return w[s & 3];
}

// Ear clipping of a simple polygon in 2D (anticlockwise); triangles as index triples.
std::vector<std::array<int, 3>> earClip(const std::vector<ON_2dPoint>& p)
{
    std::vector<std::array<int, 3>> out;
    std::vector<int> idx(p.size());
    for (size_t i = 0; i < p.size(); ++i) idx[i] = int(i);
    auto cross = [](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    int guard = 0;
    while (idx.size() > 3 && guard++ < 10000) {
        bool cut = false;
        const size_t n = idx.size();
        for (size_t i = 0; i < n; ++i) {
            const int a = idx[(i + n - 1) % n], b = idx[i], c = idx[(i + 1) % n];
            if (cross(p[size_t(a)], p[size_t(b)], p[size_t(c)]) <= 1e-12) continue;
            bool inside = false;
            for (int q : idx) {
                if (q == a || q == b || q == c) continue;
                const ON_2dPoint& x = p[size_t(q)];
                if (x.DistanceTo(p[size_t(a)]) < 1e-9 || x.DistanceTo(p[size_t(b)]) < 1e-9 || x.DistanceTo(p[size_t(c)]) < 1e-9) continue;
                if (cross(p[size_t(a)], p[size_t(b)], x) >= 0 && cross(p[size_t(b)], p[size_t(c)], x) >= 0 && cross(p[size_t(c)], p[size_t(a)], x) >= 0) {
                    inside = true;
                    break;
                }
            }
            if (inside) continue;
            out.push_back({a, b, c});
            idx.erase(idx.begin() + long(i));
            cut = true;
            break;
        }
        if (!cut) {
            // Only flat corners left (points along a straight run): a fan closes what is left.
            for (size_t i = 1; i + 1 < idx.size(); ++i) out.push_back({idx[0], idx[i], idx[i + 1]});
            idx.clear();
            break;
        }
    }
    if (idx.size() == 3) out.push_back({idx[0], idx[1], idx[2]});
    return out;
}

}  // namespace

TileSeam tileSeamCheck(const ON_Mesh& unitIn)
{
    TileSeam r;
    const ON_Mesh m = weldedCopy(unitIn);
    std::array<std::set<int>, 4> pts;
    for (const auto& [a, b] : openEdges(m)) {
        const ON_3dPoint pa(m.m_V[a]), pb(m.m_V[b]);
        bool placed = false;
        for (int s = 0; s < 4; ++s)
            if (onSide(pa, s) && onSide(pb, s)) {
                pts[size_t(s)].insert(a);
                pts[size_t(s)].insert(b);
                placed = true;
            }
        if (!placed) ++r.loose;
    }
    std::array<TW, 4> tw;
    for (int s = 0; s < 4; ++s) {
        for (int i : pts[size_t(s)]) tw[size_t(s)].push_back(sideTW(ON_3dPoint(m.m_V[i]), s));
        r.points[s] = int(tw[size_t(s)].size());
    }
    if (tw[0].empty() && tw[1].empty() && tw[2].empty() && tw[3].empty()) {
        r.kind = "standalone";
        return r;
    }
    // Opposite sides: side s meets side s + 2 of the next face along.
    for (int s = 0; s < 2; ++s)
        if (!sameSet(tw[size_t(s)], mirrored(tw[size_t(s + 2)]))) {
            r.kind = "open";
            r.why = tr("%1 does not match %2.", tr(sideWords(s + 2)), tr(sideWords(s)));
            return r;
        }
    bool any = true;
    for (int s = 0; s < 4 && any; ++s)
        if (!sameSet(tw[size_t(s)], tw[0]) || !sameSet(tw[size_t(s)], mirrored(tw[size_t(s)]))) any = false;
    r.kind = any ? "any" : "grid";
    return r;
}

ON_Mesh tileCap(const ON_Mesh& unitIn, int side)
{
    ON_Mesh cap;
    const ON_Mesh m = weldedCopy(unitIn);
    // The open edges on this side, chained.
    std::map<int, int> nextOf;
    for (const auto& [a, b] : openEdges(m))
        if (onSide(ON_3dPoint(m.m_V[a]), side) && onSide(ON_3dPoint(m.m_V[b]), side)) nextOf[a] = b;
    if (nextOf.empty()) return cap;
    std::map<int, int> prevOf;
    for (const auto& [a, b] : nextOf) prevOf[b] = a;
    auto tw = [&](int i) { return sideTW(ON_3dPoint(m.m_V[i]), side); };
    std::vector<std::vector<int>> chains;
    std::set<int> used;
    // Open chains first (starting where nothing leads in), then closed loops.
    for (const auto& [a, b] : nextOf) {
        (void)b;
        if (prevOf.count(a) || used.count(a)) continue;
        std::vector<int> c{a};
        used.insert(a);
        for (int x = a; nextOf.count(x);) {
            x = nextOf[x];
            c.push_back(x);
            if (used.count(x)) break;
            used.insert(x);
        }
        chains.push_back(c);
    }
    std::vector<std::vector<int>> loops;
    for (const auto& [a, b] : nextOf) {
        (void)b;
        if (used.count(a)) continue;
        std::vector<int> c{a};
        used.insert(a);
        for (int x = nextOf[a]; x != a && nextOf.count(x) && !used.count(x); x = nextOf[x]) {
            c.push_back(x);
            used.insert(x);
        }
        loops.push_back(c);
    }
    // Open chains end on the corner posts (t = 0 or 1): joined up the posts into loops; a chain's end is followed by the
    // nearest chain start on the same post.
    if (!chains.empty()) {
        std::vector<char> taken(chains.size(), 0);
        for (size_t c0 = 0; c0 < chains.size(); ++c0) {
            if (taken[c0]) continue;
            std::vector<int> loop;
            size_t c = c0;
            bool ok = true;
            for (int guard = 0; guard < 64; ++guard) {
                taken[c] = 1;
                for (int v : chains[c])
                    if (loop.empty() || loop.back() != v) loop.push_back(v);
                const ON_2dPoint end = tw(chains[c].back());
                size_t best = chains.size();
                double bestD = 1e300;
                for (size_t d = 0; d < chains.size(); ++d) {
                    const ON_2dPoint st = tw(chains[d].front());
                    if (std::fabs(st.x - end.x) > 1e-5) continue;
                    if (d != c0 && taken[d]) continue;
                    const double dist = std::fabs(st.y - end.y);
                    if (dist < bestD) bestD = dist, best = d;
                }
                if (best == chains.size()) {
                    ok = false;
                    break;
                }
                if (best == c0) break;
                c = best;
            }
            if (ok && loop.size() >= 3) loops.push_back(loop);
        }
    }
    // Each loop triangulated in (t, w), facing out of the box.
    const ON_3dVector out = sideOut(side);
    for (const auto& loop : loops) {
        if (loop.size() < 3) continue;
        std::vector<ON_2dPoint> p2;
        for (int i : loop) p2.push_back(tw(i));
        double area = 0;
        for (size_t k = 0; k < p2.size(); ++k) {
            const auto& a = p2[k];
            const auto& b = p2[(k + 1) % p2.size()];
            area += a.x * b.y - b.x * a.y;
        }
        std::vector<int> order = loop;
        if (area < 0) {
            std::reverse(order.begin(), order.end());
            std::reverse(p2.begin(), p2.end());
        }
        const int base = cap.m_V.Count();
        for (int i : order) cap.m_V.Append(m.m_V[i]);
        for (const auto& t : earClip(p2)) {
            ON_MeshFace f;
            int a = base + t[0], b = base + t[1], c = base + t[2];
            const ON_3dVector nrm = ON_CrossProduct(ON_3dPoint(cap.m_V[b]) - ON_3dPoint(cap.m_V[a]), ON_3dPoint(cap.m_V[c]) - ON_3dPoint(cap.m_V[a]));
            if (nrm * out < 0) std::swap(b, c);
            f.vi[0] = a, f.vi[1] = b, f.vi[2] = c, f.vi[3] = c;
            cap.m_F.Append(f);
        }
    }
    return cap;
}

std::vector<std::string> tileStrandUnits()
{
    return {"weave_plain", "weave_basket", "weave_twill", "woven", "wire_square", "knit_stockinette", "chainmail_4in1",
            "chain_link", "chainmail", "rope", "cable_twist", "truchet_arcs"};
}

TileClearance tileClearance(const ON_Mesh& unit, const TileOptions& o)
{
    TileClearance r;
    TileCage flat;
    const int n = 4;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) flat.pts.emplace_back(i, j, 0);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int a = j * (n + 1) + i;
            flat.faces.push_back({a, a + 1, a + n + 2, a + n + 1});
        }
    flat.normals.assign(flat.pts.size(), ON_3dVector::ZAxis);
    ON_Mesh m = tileFaces(flat, unit, o).mesh;
    if (!m.HasVertexNormals()) m.ComputeVertexNormals();
    const int nv = m.m_V.Count();
    // Pieces.
    std::vector<int> parent(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) parent[size_t(i)] = i;
    auto root = [&](int x) {
        while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
        return x;
    };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        for (int k = 1; k < 4; ++k) parent[size_t(root(f.vi[k]))] = root(f.vi[0]);
    }
    std::set<int> roots;
    for (int i = 0; i < nv; ++i) roots.insert(root(i));
    r.pieces = int(roots.size());
    if (r.pieces < 2) return r;
    // Points near points of other pieces (a grid of cells `reach` wide).
    const double reach = 0.12;
    struct Key {
        long long x, y, z;
        bool operator==(const Key&) const = default;
    };
    struct Hash {
        size_t operator()(const Key& k) const { return size_t(k.x * 73856093LL) ^ size_t(k.y * 19349663LL) ^ size_t(k.z * 83492791LL); }
    };
    std::unordered_map<Key, std::vector<int>, Hash> grid;
    auto keyOf = [&](const ON_3dPoint& p) { return Key{(long long)std::floor(p.x / reach), (long long)std::floor(p.y / reach), (long long)std::floor(p.z / reach)}; };
    for (int i = 0; i < nv; ++i) grid[keyOf(ON_3dPoint(m.m_V[i]))].push_back(i);
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint p(m.m_V[i]);
        const Key k = keyOf(p);
        const int ri = root(i);
        int best = -1;
        double bestD = reach;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid.find(Key{k.x + dx, k.y + dy, k.z + dz});
                    if (it == grid.end()) continue;
                    for (int j : it->second) {
                        if (root(j) == ri) continue;
                        const double d = p.DistanceTo(ON_3dPoint(m.m_V[j]));
                        if (d < bestD) bestD = d, best = j;
                    }
                }
        if (best < 0) continue;
        // Inside the other piece when it lies behind that piece's surface at its nearest point.
        const double side = (p - ON_3dPoint(m.m_V[best])) * ON_3dVector(m.m_N[best]);
        r.gap = std::min(r.gap, side < 0 ? side : bestD);
    }
    return r;
}

TileMeshCheck tileMeshCheck(const ON_Mesh& m)
{
    TileMeshCheck r;
    r.faces = m.m_F.Count();
    r.points = m.m_V.Count();
    std::unordered_map<long long, int> count;
    count.reserve(size_t(m.m_F.Count()) * 2);
    std::set<std::vector<int>> seen;
    std::vector<int> parent(size_t(m.m_V.Count()));
    for (size_t i = 0; i < parent.size(); ++i) parent[i] = int(i);
    auto root = [&](int x) {
        while (parent[size_t(x)] != x) x = parent[size_t(x)] = parent[size_t(parent[size_t(x)])];
        return x;
    };
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        const int n = f.IsQuad() ? 4 : 3;
        std::vector<int> key;
        for (int k = 0; k < n; ++k) {
            const int a = f.vi[k], b = f.vi[(k + 1) % n];
            key.push_back(a);
            if (a != b) {
                const auto e = SubDNet::key(a, b);
                ++count[(long long)e.first * 0x100000000LL + e.second];
            }
            parent[size_t(root(a))] = root(b);
        }
        std::sort(key.begin(), key.end());
        if (!seen.insert(key).second) ++r.duplicates;
    }
    for (const auto& [e, c] : count) {
        if (c == 1) ++r.naked;
        else if (c > 2) ++r.nonManifold;
    }
    std::set<int> roots;
    for (int i = 0; i < m.m_F.Count(); ++i) roots.insert(root(m.m_F[i].vi[0]));
    r.pieces = int(roots.size());
    return r;
}

int weldMeshPoints(ON_Mesh& m, double tol)
{
    const int nv = m.m_V.Count();
    if (nv == 0 || !(tol > 0)) return 0;
    struct Key {
        long long x, y, z;
        bool operator==(const Key&) const = default;
    };
    struct Hash {
        size_t operator()(const Key& k) const
        {
            return size_t(k.x * 73856093LL) ^ size_t(k.y * 19349663LL) ^ size_t(k.z * 83492791LL);
        }
    };
    std::unordered_map<Key, std::vector<int>, Hash> grid;
    std::vector<ON_3dPoint> kept;
    std::vector<int> map(static_cast<size_t>(nv), -1);
    auto keyOf = [&](const ON_3dPoint& p) { return Key{(long long)std::floor(p.x / tol), (long long)std::floor(p.y / tol), (long long)std::floor(p.z / tol)}; };
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint p(m.m_V[i]);
        const Key k = keyOf(p);
        int found = -1;
        for (long long dx = -1; dx <= 1 && found < 0; ++dx)
            for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                for (long long dz = -1; dz <= 1 && found < 0; ++dz) {
                    const auto it = grid.find(Key{k.x + dx, k.y + dy, k.z + dz});
                    if (it == grid.end()) continue;
                    for (int j : it->second)
                        if (kept[size_t(j)].DistanceTo(p) <= tol) {
                            found = j;
                            break;
                        }
                }
        if (found < 0) {
            found = int(kept.size());
            kept.push_back(p);
            grid[k].push_back(found);
        }
        map[size_t(i)] = found;
    }
    ON_Mesh out;
    for (const ON_3dPoint& p : kept) out.m_V.Append(ON_3fPoint(p));
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        std::vector<int> loop;
        for (int k = 0; k < (f.IsQuad() ? 4 : 3); ++k) {
            const int v = map[size_t(f.vi[k])];
            if (std::find(loop.begin(), loop.end(), v) == loop.end()) loop.push_back(v);
        }
        if (loop.size() < 3) continue;
        ON_MeshFace g;
        g.vi[0] = loop[0], g.vi[1] = loop[1], g.vi[2] = loop[2], g.vi[3] = loop.size() == 4 ? loop[3] : loop[2];
        out.m_F.Append(g);
    }
    const int joined = nv - int(kept.size());
    m = out;
    return joined;
}

namespace {

std::string settingsTilesFolder()
{
    namespace fs = std::filesystem;
    if (const char* s = std::getenv("DNURBS_SETTINGS_DIR"); s && *s) return (fs::path(s) / "tiles").string();
    const std::string support = supportFolder();
    return support.empty() ? std::string() : (fs::path(support) / "Sophicfire" / "tiles").string();
}

std::mutex& folderMutex()
{
    static std::mutex m;
    return m;
}
std::string& folderOverride()
{
    static std::string s;
    return s;
}

std::string lowered(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string jsonEscaped(const std::string& s)
{
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o;
}

}  // namespace

// ---------------------------------------------------------------- the library

bool tileNormalized(const ON_Mesh& in, ON_Mesh& out)
{
    if (in.m_F.Count() == 0 || in.m_V.Count() == 0) return false;
    const ON_BoundingBox bb = in.BoundingBox();
    if (!bb.IsValid()) return false;
    out = ON_Mesh();
    for (int i = 0; i < in.m_V.Count(); ++i) {
        const ON_3dPoint p(in.m_V[i]);
        ON_3dPoint q;
        for (int d = 0; d < 3; ++d) {
            const double size = bb.m_max[d] - bb.m_min[d];
            q[d] = size > 1e-12 ? (p[d] - bb.m_min[d]) / size : 0.5;
        }
        out.m_V.Append(ON_3fPoint(q));
    }
    out.m_F = in.m_F;
    out.ComputeVertexNormals();
    return true;
}

ON_Mesh tileUnitMesh(const ON_Mesh& in)
{
    if (in.m_F.Count() == 0) return {};
    const ON_BoundingBox bb = in.BoundingBox();
    // Inside the box, or reaching a little out of it the way some units do (chain-mail rings that link into the next
    // face's, scales over the next row) while spanning most of it.
    const double e = 1e-6, margin = 0.35;
    if (bb.IsValid() && bb.m_min.x >= -e && bb.m_min.y >= -e && bb.m_min.z >= -e && bb.m_max.x <= 1 + e && bb.m_max.y <= 1 + e &&
        bb.m_max.z <= 1 + e)
        return in;
    if (bb.IsValid() && bb.m_min.x >= -margin && bb.m_min.y >= -margin && bb.m_min.z >= -margin && bb.m_max.x <= 1 + margin &&
        bb.m_max.y <= 1 + margin && bb.m_max.z <= 1 + margin && bb.m_max.x - bb.m_min.x > 0.6 && bb.m_max.y - bb.m_min.y > 0.6)
        return in;
    ON_Mesh out;
    tileNormalized(in, out);
    return out;
}

std::string tileUserFolder()
{
    std::lock_guard<std::mutex> lock(folderMutex());
    return folderOverride().empty() ? settingsTilesFolder() : folderOverride();
}

void setTileUserFolder(const std::string& folder)
{
    std::lock_guard<std::mutex> lock(folderMutex());
    folderOverride() = folder;
}

std::vector<std::string> tileUserNames()
{
    namespace fs = std::filesystem;
    std::vector<std::string> out;
    const std::string dir = tileUserFolder();
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    for (const auto& e : fs::directory_iterator(dir, ec)) {
        if (e.path().extension() != ".json") continue;
        fs::path obj = e.path();
        obj.replace_extension(".obj");
        if (fs::is_regular_file(obj, ec)) out.push_back(e.path().stem().string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool saveUserTile(const std::string& name, const ON_Mesh& mesh, std::string& why, TileSeam* seam)
{
    namespace fs = std::filesystem;
    if (name.empty() || name.size() > 60) {
        why = tr("A tile name is 1 to 60 letters long.");
        return false;
    }
    for (char c : name)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_')) {
            why = tr("A tile name has only letters, digits, spaces, - and _.");
            return false;
        }
    if (tileBuiltIn(name)) {
        why = tr("That is the name of a built-in tile.");
        return false;
    }
    // As it is when it lies in the unit box already (a unit made to fit), else scaled into it.
    const ON_Mesh unit = tileUnitMesh(mesh);
    if (unit.m_F.Count() == 0) {
        why = tr("The mesh has no faces.");
        return false;
    }
    if (seam) *seam = tileSeamCheck(unit);
    const std::string dir = tileUserFolder();
    std::error_code ec;
    if (dir.empty() || (!fs::create_directories(dir, ec) && !fs::is_directory(dir, ec))) {
        why = tr("The tile folder could not be made.");
        return false;
    }
    {
        std::ofstream f(fs::path(dir) / (name + ".obj"), std::ios::binary);
        f << meshToObj(unit);
        if (!f) {
            why = tr("The tile could not be written.");
            return false;
        }
    }
    std::ofstream j(fs::path(dir) / (name + ".json"), std::ios::binary);
    j << "{\n  \"format\": \"dnurbs-tile\",\n  \"version\": 1,\n  \"name\": \"" << jsonEscaped(name) << "\",\n  \"mesh\": \""
      << jsonEscaped(name) << ".obj\",\n  \"vertices\": " << unit.m_V.Count() << ",\n  \"faces\": " << unit.m_F.Count() << "\n}\n";
    if (!j) {
        why = tr("The tile could not be written.");
        return false;
    }
    return true;
}

std::optional<ON_Mesh> tileUnit(const std::string& name)
{
    if (auto b = tileBuiltIn(name)) return b;
    namespace fs = std::filesystem;
    const std::string dir = tileUserFolder();
    if (dir.empty()) return std::nullopt;
    // The person's own units by name, letters' case ignored.
    for (const std::string& n : tileUserNames())
        if (lowered(n) == lowered(name)) {
            std::ifstream f(fs::path(dir) / (n + ".obj"), std::ios::binary);
            std::stringstream ss;
            ss << f.rdbuf();
            ON_Mesh m;
            if (meshFromObj(ss.str(), m)) return m;
        }
    return std::nullopt;
}

std::vector<std::string> tileAllNames()
{
    std::vector<std::string> out = tileBuiltInNames();
    for (const std::string& n : tileUserNames()) out.push_back(n);
    return out;
}

std::string meshToObj(const ON_Mesh& m)
{
    std::ostringstream o;
    o.precision(9);
    o << "# Sophicfire tile unit\n";
    for (int i = 0; i < m.m_V.Count(); ++i) o << "v " << m.m_V[i].x << ' ' << m.m_V[i].y << ' ' << m.m_V[i].z << '\n';
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        o << "f " << f.vi[0] + 1 << ' ' << f.vi[1] + 1 << ' ' << f.vi[2] + 1;
        if (f.IsQuad()) o << ' ' << f.vi[3] + 1;
        o << '\n';
    }
    return o.str();
}

bool meshFromObj(const std::string& text, ON_Mesh& m)
{
    m = ON_Mesh();
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            double x = 0, y = 0, z = 0;
            ls >> x >> y >> z;
            m.m_V.Append(ON_3fPoint(float(x), float(y), float(z)));
        } else if (tag == "f") {
            std::vector<int> idx;
            std::string w;
            while (ls >> w) {
                const int i = std::atoi(w.c_str());  // "7", "7/1/2": the point's number comes first
                idx.push_back(i > 0 ? i - 1 : m.m_V.Count() + i);
            }
            // n-gons as fans of triangles.
            for (size_t k = 1; k + 1 < idx.size(); ++k) {
                ON_MeshFace f;
                if (idx.size() == 4 && k == 1) {
                    f.vi[0] = idx[0], f.vi[1] = idx[1], f.vi[2] = idx[2], f.vi[3] = idx[3];
                    m.m_F.Append(f);
                    break;
                }
                f.vi[0] = idx[0], f.vi[1] = idx[k], f.vi[2] = idx[k + 1], f.vi[3] = idx[k + 1];
                m.m_F.Append(f);
            }
        }
    }
    for (int i = 0; i < m.m_F.Count(); ++i)
        for (int k = 0; k < 4; ++k)
            if (m.m_F[i].vi[k] < 0 || m.m_F[i].vi[k] >= m.m_V.Count()) return false;
    if (m.m_F.Count() == 0) return false;
    m.ComputeVertexNormals();
    return true;
}

}  // namespace dn
