// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshCleanup.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <tuple>

#include "core/MeshEditing.h"

namespace dn {

namespace {

// Drops what no longer matches the faces (ngons, face normals, cached topology); face normals are worked out again.
void facesChanged(ON_Mesh& m)
{
    if (m.HasNgons()) m.RemoveAllNgons();
    m.DestroyRuntimeCache(true);
    m.m_FN.Destroy();
    m.ComputeFaceNormals();
}

}  // namespace

double quadOffPlane(const ON_Mesh& m, int fi)
{
    const ON_MeshFace& f = m.m_F[fi];
    if (!f.IsQuad()) return 0;
    ON_3dVector c = ON_3dVector::ZeroVector;
    for (int i = 0; i < 4; ++i) c += ON_3dVector(m.Vertex(f.vi[i]));
    const ON_3dPoint centre(c / 4);
    const ON_3dVector n = faceNormal(m, fi);
    if (n.IsZero()) return 0;
    double off = 0;
    for (int i = 0; i < 4; ++i) off = std::max(off, std::abs((m.Vertex(f.vi[i]) - centre) * n));
    return off;
}

int triangulateMesh(ON_Mesh& m, bool onlyNonPlanar, double tol)
{
    const int nf = m.m_F.Count();
    ON_SimpleArray<ON_MeshFace> faces(nf * 2);
    int cut = 0;
    for (int fi = 0; fi < nf; ++fi) {
        const ON_MeshFace f = m.m_F[fi];
        if (!f.IsQuad() || (onlyNonPlanar && quadOffPlane(m, fi) <= tol)) {
            faces.Append(f);
            continue;
        }
        const int a = f.vi[0], b = f.vi[1], c = f.vi[2], d = f.vi[3];
        ON_MeshFace t1, t2;
        // The shorter diagonal; two of the same length (a square: the user saw a regular grid cut every which way, marked
        // 20261113-225037) by a fixed rule, so neighbouring squares are cut alike: through the corner furthest back along
        // one slanting direction (the same corner of every square of a grid, whichever corner its face starts at).
        const double ac = m.Vertex(a).DistanceTo(m.Vertex(c)), bd = m.Vertex(b).DistanceTo(m.Vertex(d));
        bool throughAC = ac < bd;
        if (std::abs(ac - bd) <= 1e-6 * (ac + bd)) {
            const ON_3dVector along(1.0, 0.6180339887, 0.3819660113);
            int first = 0;
            for (int k = 1; k < 4; ++k)
                if (ON_3dVector(m.Vertex(f.vi[k])) * along < ON_3dVector(m.Vertex(f.vi[first])) * along) first = k;
            throughAC = first == 0 || first == 2;
        }
        if (throughAC) {
            t1.vi[0] = a, t1.vi[1] = b, t1.vi[2] = t1.vi[3] = c;
            t2.vi[0] = a, t2.vi[1] = c, t2.vi[2] = t2.vi[3] = d;
        } else {
            t1.vi[0] = a, t1.vi[1] = b, t1.vi[2] = t1.vi[3] = d;
            t2.vi[0] = b, t2.vi[1] = c, t2.vi[2] = t2.vi[3] = d;
        }
        faces.Append(t1);
        faces.Append(t2);
        ++cut;
    }
    if (cut) {
        m.m_F = faces;
        facesChanged(m);
    }
    return cut;
}

std::vector<ON_Mesh> splitDisjointMesh(const ON_Mesh& m)
{
    std::vector<ON_Mesh> pieces;
    const int nf = m.m_F.Count();
    if (!nf) return pieces;
    const ON_MeshTopology& top = m.Topology();
    // Faces joined through the places of their corners.
    std::vector<int> parent(static_cast<size_t>(nf));
    std::iota(parent.begin(), parent.end(), 0);
    auto find = [&](int a) {
        while (parent[size_t(a)] != a) a = parent[size_t(a)] = parent[size_t(parent[size_t(a)])];
        return a;
    };
    std::vector<int> firstFace(size_t(top.m_topv.Count()), -1);
    for (int fi = 0; fi < nf; ++fi)
        for (int v : m.m_F[fi].vi) {
            int& first = firstFace[size_t(top.m_topv_map[v])];
            if (first < 0) first = fi;
            else {
                const int a = find(first), b = find(fi);
                if (a != b) parent[size_t(std::max(a, b))] = std::min(a, b);
            }
        }
    std::vector<int> pieceOf(size_t(nf), -1);
    std::vector<std::vector<int>> faces;
    for (int fi = 0; fi < nf; ++fi) {
        int& p = pieceOf[size_t(find(fi))];
        if (p < 0) {
            p = int(faces.size());
            faces.emplace_back();
        }
        faces[size_t(p)].push_back(fi);
    }
    for (const auto& f : faces) pieces.push_back(meshOfFaces(m, f));
    return pieces;
}

CullResult cullDegenerateMeshFaces(ON_Mesh& m, double tol)
{
    CullResult r;
    const int nf = m.m_F.Count(), nv = m.m_V.Count();
    std::vector<int> keep;
    for (int fi = 0; fi < nf; ++fi) {
        ON_MeshFace& f = m.m_F[fi];
        // The corners at separate places, in order round the face.
        const int k = f.IsQuad() ? 4 : 3;
        int corner[4], n = 0;
        for (int s = 0; s < k; ++s) {
            const int v = f.vi[s];
            if (v < 0 || v >= nv) continue;
            bool repeat = false;
            for (int j = 0; j < n; ++j) repeat = repeat || m.Vertex(corner[j]).DistanceTo(m.Vertex(v)) <= tol;
            if (!repeat) corner[n++] = v;
        }
        if (n < 3) {
            ++r.removed;
            continue;
        }
        // No area: its height across its longest side within the tolerance.
        double area = 0, longest = 0;
        for (int j = 1; j + 1 < n; ++j)
            area += ON_CrossProduct(m.Vertex(corner[j]) - m.Vertex(corner[0]), m.Vertex(corner[j + 1]) - m.Vertex(corner[0])).Length() / 2;
        for (int j = 0; j < n; ++j) longest = std::max(longest, m.Vertex(corner[j]).DistanceTo(m.Vertex(corner[(j + 1) % n])));
        const double height = n == 3 ? 2 * area / longest : area / longest;
        if (!(longest > 0) || height <= tol) {
            ++r.removed;
            continue;
        }
        if (n == 3 && k == 4) {
            f.vi[0] = corner[0], f.vi[1] = corner[1], f.vi[2] = f.vi[3] = corner[2];
            ++r.toTriangles;
        }
        keep.push_back(fi);
    }
    if (!r.removed && !r.toTriangles) {
        // Only vertices no face uses, if any.
        std::vector<char> used(size_t(nv), 0);
        for (int fi = 0; fi < nf; ++fi)
            for (int v : m.m_F[fi].vi) used[size_t(v)] = 1;
        if (std::count(used.begin(), used.end(), 1) == nv) return r;
    }
    ON_Mesh out = meshOfFaces(m, keep);
    r.vertices = nv - out.m_V.Count();
    m = out;
    facesChanged(m);
    return r;
}


MeshProblems meshProblems(const ON_Mesh& mesh)
{
    MeshProblems r;
    const int nv = mesh.m_V.Count(), nf = mesh.m_F.Count();
    r.faces = nf, r.vertices = nv;
    auto at = [&](int v) { return mesh.HasDoublePrecisionVertices() ? mesh.m_dV[v] : ON_3dPoint(mesh.m_V[v]); };
    // Vertices at one place as one.
    std::vector<int> same(size_t(std::max(nv, 0)));
    std::map<std::tuple<float, float, float>, int> placed;
    for (int v = 0; v < nv; ++v) {
        const ON_3fPoint& p = mesh.m_V[v];
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) ++r.notFinite;
        same[size_t(v)] = placed.emplace(std::make_tuple(p.x, p.y, p.z), v).first->second;
    }
    std::vector<char> used(size_t(std::max(nv, 0)), 0);
    // Pieces: faces joined through shared places (union-find on the places).
    std::vector<int> up(size_t(std::max(nv, 0)));
    std::iota(up.begin(), up.end(), 0);
    auto root = [&](int a) {
        while (up[size_t(a)] != a) a = up[size_t(a)] = up[size_t(up[size_t(a)])];
        return a;
    };
    std::map<std::pair<int, int>, std::pair<int, int>> edges;  // (low, high) place -> uses low->high, uses high->low
    for (int f = 0; f < nf; ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int n = F.IsQuad() ? 4 : 3;
        bool bad = false;
        for (int k = 0; k < n; ++k) {
            if (F.vi[k] < 0 || F.vi[k] >= nv) {
                bad = true;
                continue;
            }
            used[size_t(F.vi[k])] = 1;
        }
        if (bad) {
            if (r.firstDegenerateFace < 0) r.firstDegenerateFace = f;
            ++r.degenerateFaces;
            continue;
        }
        int c[4];
        for (int k = 0; k < n; ++k) c[k] = same[size_t(F.vi[k])];
        // No area: a place twice among three corners, or the corners on a line.
        const ON_3dPoint a = at(F.vi[0]), b = at(F.vi[1]), d = at(F.vi[2]);
        const double area2 = ON_CrossProduct(b - a, d - a).Length() + (n == 4 ? ON_CrossProduct(d - a, at(F.vi[3]) - a).Length() : 0.0);
        const double size = std::max({a.DistanceTo(b), b.DistanceTo(d), d.DistanceTo(a), 1e-300});
        const bool twice = c[0] == c[1] || c[1] == c[2] || c[2] == c[0] || (n == 4 && (c[3] == c[0] || c[3] == c[2]));
        if ((twice && n == 3) || !(area2 > 1e-12 * size * size)) {
            if (r.firstDegenerateFace < 0) r.firstDegenerateFace = f, r.firstDegenerate = a;
            ++r.degenerateFaces;
            continue;
        }
        for (int k = 0; k < n; ++k) {
            const int p = c[k], q = c[(k + 1) % n];
            if (p == q) continue;
            up[size_t(root(p))] = root(q);
            auto& e = edges[{std::min(p, q), std::max(p, q)}];
            (p < q ? e.first : e.second) += 1;
        }
    }
    for (int v = 0; v < nv; ++v)
        if (!used[size_t(v)]) ++r.unusedVertices;
    for (const auto& [key, uses] : edges) {
        const int n = uses.first + uses.second;
        const ON_3dPoint mid = 0.5 * (at(key.first) + at(key.second));
        if (n == 1) ++r.nakedEdges;
        if (n > 2) {
            if (!r.firstNonManifold.IsValid()) r.firstNonManifold = mid;
            ++r.nonManifoldEdges;
        } else if (uses.first == 2 || uses.second == 2) {
            if (!r.firstFlipped.IsValid()) r.firstFlipped = mid;
            ++r.flippedEdges;
        }
    }
    std::vector<char> seen(size_t(std::max(nv, 0)), 0);
    for (const auto& [key, uses] : edges) {
        (void)uses;
        const int rt = root(key.first);
        if (!seen[size_t(rt)]) seen[size_t(rt)] = 1, ++r.pieces;
    }
    return r;
}

std::string MeshProblems::text() const
{
    auto pt = [](const ON_3dPoint& p) {
        char b[96];
        std::snprintf(b, sizeof b, "%.4g,%.4g,%.4g", p.x, p.y, p.z);
        return std::string(b);
    };
    std::vector<std::string> parts;
    if (notFinite) parts.push_back(std::to_string(notFinite) + " vertices that are not finite numbers");
    if (degenerateFaces) {
        std::string s = std::to_string(degenerateFaces) + (degenerateFaces == 1 ? " face" : " faces") +
                        " with no area or a corner twice (first: face " + std::to_string(firstDegenerateFace);
        if (firstDegenerate.IsValid()) s += " at " + pt(firstDegenerate);
        parts.push_back(s + ")");
    }
    if (unusedVertices) parts.push_back(std::to_string(unusedVertices) + (unusedVertices == 1 ? " vertex" : " vertices") + " no face uses");
    if (nonManifoldEdges)
        parts.push_back(std::to_string(nonManifoldEdges) + (nonManifoldEdges == 1 ? " edge" : " edges") +
                        " shared by more than two faces (non-manifold; first at " + pt(firstNonManifold) + ")");
    if (flippedEdges)
        parts.push_back(std::to_string(flippedEdges) + (flippedEdges == 1 ? " edge" : " edges") +
                        " where the two faces run the same way (a face turned over: normals not consistent; first at " + pt(firstFlipped) + ")");
    if (pieces > 1) parts.push_back(std::to_string(pieces) + " separate pieces");
    if (parts.empty()) return "no problems found";
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : "; ") + p;
    return out;
}

}  // namespace dn
