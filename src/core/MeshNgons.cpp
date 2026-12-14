// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// AddNgonsToMesh, DeleteMeshNgons, PackSubDFaces and 3DFace (docs/commands/remesh_ngons.md).
#include "core/MeshNgons.h"

#include <algorithm>
#include <cmath>
#include <map>

#include "core/SubDNet.h"

namespace dn {

int addNgonsToMesh(ON_Mesh& mesh, double angleDegrees)
{
    const int nf = mesh.m_F.Count();
    if (nf < 2) return 0;
    mesh.DestroyTopology();
    const ON_MeshTopology& top = mesh.Topology();
    std::vector<ON_3dVector> n(size_t(nf), ON_3dVector::ZeroVector);
    for (int f = 0; f < nf; ++f) {
        ON_3dVector v;
        if (mesh.m_F[f].ComputeFaceNormal(mesh.m_V.Array(), v)) n[size_t(f)] = v;
    }
    std::vector<char> taken(size_t(nf), 0);
    for (int f = 0; f < nf; ++f)
        if (mesh.NgonCount() > 0 && mesh.NgonIndexFromFaceIndex(unsigned(f)) != ON_UNSET_UINT_INDEX) taken[size_t(f)] = 1;
    const double cosTol = std::cos(std::clamp(angleDegrees, 0.0, 89.0) * ON_PI / 180);
    std::vector<std::vector<unsigned>> groups;
    for (int seed = 0; seed < nf; ++seed) {
        if (taken[size_t(seed)] || n[size_t(seed)].IsZero()) continue;
        taken[size_t(seed)] = 1;
        std::vector<unsigned> group{unsigned(seed)};
        for (size_t at = 0; at < group.size(); ++at) {
            const ON_MeshTopologyFace& tf = top.m_topf[int(group[at])];
            for (int k = 0; k < (tf.IsQuad() ? 4 : 3); ++k) {
                const ON_MeshTopologyEdge& e = top.m_tope[tf.m_topei[k]];
                if (e.m_topf_count != 2) continue;
                for (int s = 0; s < 2; ++s) {
                    const int g = e.m_topfi[s];
                    if (taken[size_t(g)] || n[size_t(g)].IsZero()) continue;
                    if (n[size_t(g)] * n[size_t(seed)] < cosTol) continue;
                    taken[size_t(g)] = 1;
                    group.push_back(unsigned(g));
                }
            }
        }
        if (group.size() >= 2) groups.push_back(std::move(group));
    }
    int added = 0;
    for (const auto& g : groups)
        if (mesh.AddNgon(unsigned(g.size()), g.data()) >= 0) ++added;
    return added;
}

int deleteMeshNgons(ON_Mesh& mesh)
{
    const int n = mesh.NgonCount();
    if (n > 0) mesh.RemoveAllNgons();
    return n;
}

std::vector<std::vector<int>> subdPieces(const ON_SubD& subd)
{
    const SubDNet net = subdNet(subd);
    std::map<std::pair<int, int>, std::vector<int>> byEdge;
    for (size_t f = 0; f < net.faces.size(); ++f) {
        const auto& F = net.faces[f];
        for (size_t i = 0; i < F.size(); ++i) byEdge[SubDNet::key(F[i], F[(i + 1) % F.size()])].push_back(int(f));
    }
    std::vector<std::vector<int>> nb(net.faces.size());
    for (const auto& [e, fs] : byEdge)
        for (int a : fs)
            for (int b : fs)
                if (a != b) nb[size_t(a)].push_back(b);
    for (auto& v : nb) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    std::vector<std::vector<int>> pieces;
    std::vector<char> seen(net.faces.size(), 0);
    for (size_t f = 0; f < net.faces.size(); ++f) {
        if (seen[f]) continue;
        seen[f] = 1;
        std::vector<int> piece{int(f)};
        for (size_t at = 0; at < piece.size(); ++at)
            for (int g : nb[size_t(piece[at])])
                if (!seen[size_t(g)]) {
                    seen[size_t(g)] = 1;
                    piece.push_back(g);
                }
        pieces.push_back(std::move(piece));
    }
    return pieces;
}

PackResult packSubDFaces(const ON_SubD& subd)
{
    PackResult r;
    const SubDNet net = subdNet(subd);
    if (net.faces.empty()) {
        r.why = "The SubD has no faces.";
        return r;
    }
    const auto pieces = subdPieces(subd);
    SubDNet packed;
    std::vector<int> pointMap(net.pts.size(), -1);
    for (const auto& piece : pieces)
        for (int f : piece) {
            std::vector<int> loop;
            for (int v : net.faces[size_t(f)]) {
                if (pointMap[size_t(v)] < 0) {
                    pointMap[size_t(v)] = int(packed.pts.size());
                    packed.pts.push_back(net.pts[size_t(v)]);
                }
                loop.push_back(pointMap[size_t(v)]);
            }
            packed.faces.push_back(std::move(loop));
        }
    for (const auto& [a, b] : net.creases)
        if (pointMap[size_t(a)] >= 0 && pointMap[size_t(b)] >= 0)
            packed.creases.insert(SubDNet::key(pointMap[size_t(a)], pointMap[size_t(b)]));
    for (int c : net.corners)
        if (pointMap[size_t(c)] >= 0) packed.corners.insert(pointMap[size_t(c)]);
    r.subd = subdOfNet(packed, &subd, &r.why);
    r.pieces = int(pieces.size());
    return r;
}

bool FaceDrawing::add(const std::vector<ON_3dPoint>& corners, double tolerance)
{
    if (corners.size() < 3 || corners.size() > 4) return false;
    std::vector<int> loop;
    std::vector<ON_3dPoint> fresh;
    for (const ON_3dPoint& p : corners) {
        int at = -1;
        for (size_t i = 0; i < pts.size() && at < 0; ++i)
            if (pts[i].DistanceTo(p) <= tolerance) at = int(i);
        for (size_t i = 0; i < fresh.size() && at < 0; ++i)
            if (fresh[i].DistanceTo(p) <= tolerance) at = int(pts.size() + i);
        if (at < 0) {
            at = int(pts.size() + fresh.size());
            fresh.push_back(p);
        }
        if (std::find(loop.begin(), loop.end(), at) != loop.end()) return false;
        loop.push_back(at);
    }
    pts.insert(pts.end(), fresh.begin(), fresh.end());
    faces.push_back(std::move(loop));
    return true;
}

ON_Mesh FaceDrawing::mesh() const
{
    ON_Mesh m(int(faces.size()), int(pts.size()), true, false);
    for (size_t i = 0; i < pts.size(); ++i) m.SetVertex(int(i), pts[i]);
    for (size_t f = 0; f < faces.size(); ++f) {
        const auto& F = faces[f];
        if (F.size() == 3) m.SetTriangle(int(f), F[0], F[1], F[2]);
        else m.SetQuad(int(f), F[0], F[1], F[2], F[3]);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

}  // namespace dn
