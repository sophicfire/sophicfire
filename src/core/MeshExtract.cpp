// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshExtract.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

#include "core/DraftAngle.h"
#include "core/MeshEditing.h"

namespace dn {

MeshExtracted extractMeshFaces(const ON_Mesh& mesh, std::vector<int> which)
{
    const int nf = mesh.m_F.Count();
    std::vector<char> taken(size_t(std::max(nf, 0)), 0);
    for (int f : which)
        if (f >= 0 && f < nf) taken[size_t(f)] = 1;
    std::vector<int> in, out;
    for (int f = 0; f < nf; ++f) (taken[size_t(f)] ? in : out).push_back(f);
    MeshExtracted r;
    r.taken = meshOfFaces(mesh, in);
    if (!out.empty()) r.rest = meshOfFaces(mesh, out);
    return r;
}

std::vector<int> connectedMeshFaces(const ON_Mesh& mesh, int start, double angleDegrees)
{
    const int nf = mesh.m_F.Count();
    if (start < 0 || start >= nf) return {};
    const ON_MeshTopology& top = mesh.Topology();
    std::vector<ON_3dVector> normal(static_cast<size_t>(nf));
    for (int f = 0; f < nf; ++f) normal[size_t(f)] = faceNormal(mesh, f);
    const bool anyAngle = !(angleDegrees > 0);
    const double minCos = std::cos(std::min(angleDegrees, 180.0) * ON_PI / 180.0) - 1e-12;
    std::vector<char> seen(size_t(nf), 0);
    std::vector<int> stack{start}, found;
    seen[size_t(start)] = 1;
    while (!stack.empty()) {
        const int f = stack.back();
        stack.pop_back();
        found.push_back(f);
        const ON_MeshFace& face = mesh.m_F[f];
        const int sides = face.IsQuad() ? 4 : 3;
        for (int k = 0; k < sides && f < top.m_topf.Count(); ++k) {
            const int e = top.m_topf[f].m_topei[k];
            if (e < 0 || e >= top.m_tope.Count()) continue;
            const ON_MeshTopologyEdge& edge = top.m_tope[e];
            for (int j = 0; j < edge.m_topf_count; ++j) {
                const int g = edge.m_topfi[j];
                if (g < 0 || g >= nf || seen[size_t(g)]) continue;
                if (!anyAngle && normal[size_t(f)] * normal[size_t(g)] < minCos) continue;
                seen[size_t(g)] = 1;
                stack.push_back(g);
            }
        }
    }
    std::sort(found.begin(), found.end());
    return found;
}

double meshFaceArea(const ON_Mesh& mesh, int fi)
{
    const ON_MeshFace& f = mesh.m_F[fi];
    const ON_3dPoint a = mesh.Vertex(f.vi[0]), b = mesh.Vertex(f.vi[1]), c = mesh.Vertex(f.vi[2]);
    double area = 0.5 * ON_CrossProduct(b - a, c - a).Length();
    if (f.IsQuad()) area += 0.5 * ON_CrossProduct(c - a, mesh.Vertex(f.vi[3]) - a).Length();
    return area;
}

std::vector<int> meshFacesByArea(const ON_Mesh& mesh, double minArea, double maxArea)
{
    std::vector<int> out;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const double a = meshFaceArea(mesh, f);
        if (a >= minArea && a <= maxArea) out.push_back(f);
    }
    return out;
}

double meshFaceAspectRatio(const ON_Mesh& mesh, int fi)
{
    const ON_MeshFace& f = mesh.m_F[fi];
    const int sides = f.IsQuad() ? 4 : 3;
    double longest = 0;
    for (int k = 0; k < sides; ++k)
        longest = std::max(longest, mesh.Vertex(f.vi[k]).DistanceTo(mesh.Vertex(f.vi[(k + 1) % sides])));
    const double area = meshFaceArea(mesh, fi);
    if (!(area > 0)) return longest > 0 ? ON_DBL_MAX : 0;
    const double width = (sides == 4 ? 1.0 : 2.0) * area / longest;
    return longest / width;
}

std::vector<int> meshFacesByAspectRatio(const ON_Mesh& mesh, double ratio)
{
    std::vector<int> out;
    for (int f = 0; f < mesh.m_F.Count(); ++f)
        if (meshFaceAspectRatio(mesh, f) > ratio) out.push_back(f);
    return out;
}

std::vector<int> meshFacesByDraftAngle(const ON_Mesh& mesh, const ON_3dVector& pull, double minDegrees, double maxDegrees)
{
    ON_3dVector dir = pull;
    if (!dir.Unitize()) return {};
    std::vector<int> out;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_3dVector n = faceNormal(mesh, f);
        if (n.IsZero()) continue;
        const double a = draftAngle(n, dir);
        if (a >= minDegrees - 1e-9 && a <= maxDegrees + 1e-9) out.push_back(f);
    }
    return out;
}

std::vector<int> duplicateMeshFaces(const ON_Mesh& mesh)
{
    // Corners by place: the topology's vertex (one per place), sorted, so order and direction do not matter.
    const ON_MeshTopology& top = mesh.Topology();
    std::map<std::array<int, 4>, int> first;
    std::vector<int> out;
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& face = mesh.m_F[f];
        const int sides = face.IsQuad() ? 4 : 3;
        std::array<int, 4> key{-1, -1, -1, -1};
        for (int k = 0; k < sides; ++k) key[size_t(k)] = top.m_topv_map[face.vi[k]];
        std::sort(key.begin(), key.begin() + sides);
        if (!first.emplace(key, f).second) out.push_back(f);
    }
    return out;
}

}  // namespace dn
