// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/ExportUv.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace dn {

namespace {

// Marks coordinates made here (ON_Mesh::m_Ttag is the mesh's own note of where its coordinates came from).
const ON_UUID kGeneratedUv = {0x5f1c2a70, 0x3b64, 0x4d1e, {0x9a, 0x51, 0x55, 0x56, 0x4d, 0x41, 0x54, 0x01}};
constexpr double kFloor = 0.7;

}  // namespace

bool uvGenerated(const ON_Mesh& m)
{
    return m.HasTextureCoordinates() && m.m_Ttag.m_mapping_id == kGeneratedUv;
}

ON_2dPoint placeUv(const ON_2dPoint& p, const UvPlacement& t)
{
    // three.js Matrix3.setUvTransform with the centre at 0, 0 (what the render window's textures use).
    const double sx = 1 / std::max(1e-4, t.w), sy = 1 / std::max(1e-4, t.h);
    const double a = t.rotation * ON_PI / 180, c = std::cos(a), s = std::sin(a);
    return ON_2dPoint(sx * c * p.x + sx * s * p.y + t.offX * sx, -sy * s * p.x + sy * c * p.y + t.offY * sy);
}

ON_Mesh meshWithUv(const ON_Mesh& m, double metresPerUnit, std::vector<int>* source)
{
    if (source) source->clear();
    if (m.HasTextureCoordinates() || m.FaceCount() == 0) return m;
    const int nV = m.VertexCount(), nF = m.FaceCount();
    const double s = metresPerUnit > 0 ? metresPerUnit : 1;
    std::vector<ON_3dPoint> P(static_cast<size_t>(nV));
    for (int i = 0; i < nV; ++i) P[size_t(i)] = m.Vertex(i) * s;
    const bool normals = m.m_N.Count() == nV;

    // Triangles: a quad is two (0 1 2, 0 2 3); `corner` says which corner of the face each triangle corner is.
    struct Tri {
        int v[3];
        int face;
        unsigned char corner[3];
    };
    std::vector<Tri> tris;
    tris.reserve(size_t(nF) * 2);
    std::vector<std::array<int, 2>> faceTris(size_t(nF), std::array<int, 2>{-1, -1});
    for (int f = 0; f < nF; ++f) {
        const ON_MeshFace& fc = m.m_F[f];
        bool ok = true;
        for (int k = 0; k < 4; ++k) ok = ok && fc.vi[k] >= 0 && fc.vi[k] < nV;
        if (!ok) continue;
        faceTris[size_t(f)][0] = int(tris.size());
        tris.push_back({{fc.vi[0], fc.vi[1], fc.vi[2]}, f, {0, 1, 2}});
        if (fc.IsQuad()) {
            faceTris[size_t(f)][1] = int(tris.size());
            tris.push_back({{fc.vi[0], fc.vi[2], fc.vi[3]}, f, {0, 2, 3}});
        }
    }
    const int nT = int(tris.size());
    std::vector<ON_3dVector> fn(static_cast<size_t>(nT));
    for (int t = 0; t < nT; ++t) {
        const Tri& tr = tris[size_t(t)];
        ON_3dVector n = ON_CrossProduct(P[size_t(tr.v[1])] - P[size_t(tr.v[0])], P[size_t(tr.v[2])] - P[size_t(tr.v[0])]);
        if (!n.Unitize()) n = ON_3dVector::ZAxis;
        if (normals) {
            const ON_3dVector sum = ON_3dVector(m.m_N[tr.v[0]]) + ON_3dVector(m.m_N[tr.v[1]]) + ON_3dVector(m.m_N[tr.v[2]]);
            if (n * sum < 0) n = -n;
        }
        fn[size_t(t)] = n;
    }
    // A wall triangle's own axes: `along` the horizontal of its plane, `up` its slope.
    auto axes = [&](int t, ON_3dVector& along, ON_3dVector& up) {
        const ON_3dVector& n = fn[size_t(t)];
        along = ON_3dVector(-n.y, n.x, 0);
        if (!along.Unitize()) along = ON_3dVector::XAxis;
        up = ON_CrossProduct(n, along);
    };
    auto isWall = [&](int t) { return std::abs(fn[size_t(t)].z) < kFloor; };

    // Edges shared by two triangles (a third triangle on an edge is left out: not a surface there).
    std::unordered_map<std::uint64_t, std::array<int, 2>> edges;
    edges.reserve(size_t(nT) * 2);
    auto ekey = [&](int i, int j) { return i < j ? std::uint64_t(i) * std::uint64_t(nV) + std::uint64_t(j) : std::uint64_t(j) * std::uint64_t(nV) + std::uint64_t(i); };
    for (int t = 0; t < nT; ++t)
        for (int k = 0; k < 3; ++k) {
            auto [it, fresh] = edges.try_emplace(ekey(tris[size_t(t)].v[k], tris[size_t(t)].v[(k + 1) % 3]), std::array<int, 2>{t, -1});
            if (!fresh && it->second[1] == -1) it->second[1] = t;
            else if (!fresh) it->second[1] = -2;  // more than two
        }

    std::vector<ON_2dPoint> uv(size_t(nT) * 3);
    std::vector<char> done(size_t(nT), 0);
    std::vector<int> queue(static_cast<size_t>(nT));
    for (int start = 0; start < nT; ++start) {
        if (done[size_t(start)]) continue;
        const Tri& st = tris[size_t(start)];
        if (!isWall(start)) {
            for (int k = 0; k < 3; ++k) uv[size_t(start) * 3 + size_t(k)] = ON_2dPoint(P[size_t(st.v[k])].x, P[size_t(st.v[k])].y);
            done[size_t(start)] = 1;
            continue;
        }
        ON_3dVector along, up;
        axes(start, along, up);
        for (int k = 0; k < 3; ++k) {
            const ON_3dVector p(P[size_t(st.v[k])]);
            uv[size_t(start) * 3 + size_t(k)] = ON_2dPoint(p * along, p * up);
        }
        done[size_t(start)] = 1;
        int head = 0, tail = 0;
        queue[size_t(tail++)] = start;
        while (head < tail) {
            const int t = queue[size_t(head++)];
            const Tri& tt = tris[size_t(t)];
            for (int e = 0; e < 3; ++e) {
                const auto it = edges.find(ekey(tt.v[e], tt.v[(e + 1) % 3]));
                if (it == edges.end() || it->second[1] < 0) continue;
                const int n = it->second[0] == t ? it->second[1] : it->second[0];
                if (done[size_t(n)] || !isWall(n)) continue;
                // The corners n shares with t keep t's coordinates; the third is placed in n's own plane from them.
                const Tri& tn = tris[size_t(n)];
                int known[3], nKnown = 0, third = -1;
                for (int k = 0; k < 3; ++k) {
                    int at = -1;
                    for (int j = 0; j < 3; ++j)
                        if (tt.v[j] == tn.v[k]) at = j;
                    if (at >= 0) {
                        uv[size_t(n) * 3 + size_t(k)] = uv[size_t(t) * 3 + size_t(at)];
                        known[nKnown++] = k;
                    } else
                        third = k;
                }
                if (third < 0 || nKnown < 2) continue;
                ON_3dVector na, nu;
                axes(n, na, nu);
                double u = 0, w = 0;
                for (int q = 0; q < nKnown; ++q) {
                    const int k = known[q];
                    const ON_3dVector d = P[size_t(tn.v[third])] - P[size_t(tn.v[k])];
                    u += uv[size_t(n) * 3 + size_t(k)].x + d * na;
                    w += uv[size_t(n) * 3 + size_t(k)].y + d * nu;
                }
                uv[size_t(n) * 3 + size_t(third)] = ON_2dPoint(u / nKnown, w / nKnown);
                done[size_t(n)] = 1;
                queue[size_t(tail++)] = n;
            }
        }
    }

    // The new mesh: a vertex once for each pair of coordinates wanted at it.
    ON_Mesh out;
    const bool dbl = m.HasDoublePrecisionVertices();
    out.m_V.Reserve(size_t(nV) + size_t(nV) / 8);
    if (dbl) out.m_dV.Reserve(size_t(nV) + size_t(nV) / 8);
    if (normals) out.m_N.Reserve(size_t(nV) + size_t(nV) / 8);
    out.m_T.Reserve(size_t(nV) + size_t(nV) / 8);
    out.m_F.Reserve(size_t(nT));
    if (source) source->reserve(size_t(nV) + size_t(nV) / 8);
    struct Given {
        int index;
        double u, w;
        int next;
    };
    std::vector<int> first(size_t(nV), -1);
    std::vector<Given> given;
    given.reserve(size_t(nV) + size_t(nV) / 8);
    auto vertexFor = [&](int v, const ON_2dPoint& c) {
        for (int g = first[size_t(v)]; g >= 0; g = given[size_t(g)].next)
            if (std::abs(given[size_t(g)].u - c.x) < 1e-4 && std::abs(given[size_t(g)].w - c.y) < 1e-4) return given[size_t(g)].index;
        const int at = out.m_V.Count();
        const ON_3dPoint p = m.Vertex(v);
        out.m_V.Append(ON_3fPoint(p));
        if (dbl) out.m_dV.Append(p);
        if (normals) out.m_N.Append(m.m_N[v]);
        out.m_T.Append(ON_2fPoint(float(c.x), float(c.y)));
        if (source) source->push_back(v);
        given.push_back({at, c.x, c.y, first[size_t(v)]});
        first[size_t(v)] = int(given.size()) - 1;
        return at;
    };
    auto same = [](const ON_2dPoint& a, const ON_2dPoint& b) { return std::abs(a.x - b.x) < 1e-4 && std::abs(a.y - b.y) < 1e-4; };
    for (int f = 0; f < nF; ++f) {
        const int a = faceTris[size_t(f)][0], b = faceTris[size_t(f)][1];
        if (a < 0) continue;
        const Tri& ta = tris[size_t(a)];
        ON_MeshFace face;
        if (b < 0) {
            for (int k = 0; k < 3; ++k) face.vi[k] = vertexFor(ta.v[k], uv[size_t(a) * 3 + size_t(k)]);
            face.vi[3] = face.vi[2];
            out.m_F.Append(face);
            continue;
        }
        const Tri& tb = tris[size_t(b)];
        if (same(uv[size_t(a) * 3], uv[size_t(b) * 3]) && same(uv[size_t(a) * 3 + 2], uv[size_t(b) * 3 + 1])) {
            for (int k = 0; k < 3; ++k) face.vi[k] = vertexFor(ta.v[k], uv[size_t(a) * 3 + size_t(k)]);
            face.vi[3] = vertexFor(tb.v[2], uv[size_t(b) * 3 + 2]);
            out.m_F.Append(face);
        } else {  // the seam runs through this quad: two triangles
            for (int k = 0; k < 3; ++k) face.vi[k] = vertexFor(ta.v[k], uv[size_t(a) * 3 + size_t(k)]);
            face.vi[3] = face.vi[2];
            out.m_F.Append(face);
            for (int k = 0; k < 3; ++k) face.vi[k] = vertexFor(tb.v[k], uv[size_t(b) * 3 + size_t(k)]);
            face.vi[3] = face.vi[2];
            out.m_F.Append(face);
        }
    }
    out.m_Ttag.m_mapping_id = kGeneratedUv;
    return out;
}

}  // namespace dn
