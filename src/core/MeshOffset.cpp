// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshOffset.h"

#include <algorithm>
#include <cmath>

#include "core/MeshEditing.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"

namespace dn {

MeshOffsetDirections meshOffsetDirections(const ON_Mesh& mesh)
{
    const int nv = mesh.m_V.Count();
    const ON_MeshTopology& top = mesh.Topology();
    const int nt = top.m_topv.Count();
    // Each face's normal, and its angle at each corner, gathered per place.
    struct Corner {
        int face;
        double angle;
    };
    std::vector<std::vector<Corner>> at(static_cast<size_t>(nt));
    std::vector<ON_3dVector> fn(size_t(mesh.m_F.Count()));
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        fn[size_t(f)] = faceNormal(mesh, f);
        if (fn[size_t(f)].IsZero()) continue;
        const ON_MeshFace& face = mesh.m_F[f];
        const int sides = face.IsQuad() ? 4 : 3;
        for (int k = 0; k < sides; ++k) {
            const ON_3dPoint p = mesh.Vertex(face.vi[k]);
            ON_3dVector a = mesh.Vertex(face.vi[(k + 1) % sides]) - p, b = mesh.Vertex(face.vi[(k + sides - 1) % sides]) - p;
            if (!a.Unitize() || !b.Unitize()) continue;
            const double angle = std::acos(std::clamp(a * b, -1.0, 1.0));
            at[size_t(top.m_topv_map[face.vi[k]])].push_back({f, angle});
        }
    }
    std::vector<ON_3dVector> normal(size_t(nt), ON_3dVector::ZeroVector);
    std::vector<double> scale(size_t(nt), 1.0);
    for (int t = 0; t < nt; ++t) {
        ON_3dVector n = ON_3dVector::ZeroVector;
        double total = 0;
        for (const Corner& c : at[size_t(t)]) n += c.angle * fn[size_t(c.face)], total += c.angle;
        if (!n.Unitize() || !(total > 0)) continue;
        double cosSum = 0;
        for (const Corner& c : at[size_t(t)]) cosSum += c.angle * (n * fn[size_t(c.face)]);
        const double meanCos = cosSum / total;
        normal[size_t(t)] = n;
        scale[size_t(t)] = meanCos > 1.0 / 3.0 ? std::max(1.0, 1.0 / meanCos) : 3.0;
    }
    MeshOffsetDirections d;
    d.normal.resize(size_t(nv), ON_3dVector::ZeroVector);
    d.scale.resize(size_t(nv), 1.0);
    for (int v = 0; v < nv; ++v) {
        const int t = top.m_topv_map[v];
        if (t < 0 || t >= nt) continue;
        d.normal[size_t(v)] = normal[size_t(t)];
        d.scale[size_t(v)] = scale[size_t(t)];
    }
    return d;
}

ON_Mesh offsetMeshLayer(const ON_Mesh& mesh, double distance, int* flipped)
{
    const MeshOffsetDirections d = meshOffsetDirections(mesh);
    ON_Mesh out(mesh);
    for (int v = 0; v < mesh.m_V.Count(); ++v)
        out.SetVertex(v, mesh.Vertex(v) + d.normal[size_t(v)] * (distance * d.scale[size_t(v)]));
    freshNormals(out);
    if (flipped) {
        int n = 0;
        // A face turned inside out: its normal reversed, or one of its sides running backwards (moving past the centre
        // of a curve reflects the face through it, which reverses every side but keeps the normal's direction).
        for (int f = 0; f < mesh.m_F.Count(); ++f) {
            const ON_3dVector before = faceNormal(mesh, f), after = faceNormal(out, f);
            if (before.IsZero()) continue;
            bool turned = after.IsZero() || before * after < 0;
            const ON_MeshFace& face = mesh.m_F[f];
            const int sides = face.IsQuad() ? 4 : 3;
            for (int k = 0; k < sides && !turned; ++k) {
                const int p = face.vi[k], q = face.vi[(k + 1) % sides];
                const ON_3dVector was = mesh.Vertex(q) - mesh.Vertex(p), now = out.Vertex(q) - out.Vertex(p);
                turned = was * now < -1e-9 * (was * was);
            }
            if (turned) ++n;
        }
        *flipped = n;
    }
    return out;
}

namespace {

// The walls between two copies of an open mesh (the same faces, `lower` below `upper` along the normals): a quad on each
// open edge, running so that it meets `upper` as it is and `lower` turned round. Vertices are shared along the walls
// and split where they bend sharply.
ON_Mesh wallsBetween(const ON_Mesh& source, const ON_Mesh& lower, const ON_Mesh& upper)
{
    const ON_MeshTopology& top = source.Topology();
    ON_Mesh walls;
    std::vector<int> low(size_t(top.m_topv.Count()), -1), up(size_t(top.m_topv.Count()), -1);
    auto vertex = [&](std::vector<int>& index, const ON_Mesh& from, int v) {
        int& i = index[size_t(top.m_topv_map[v])];
        if (i < 0) {
            i = walls.m_V.Count();
            walls.SetVertex(i, from.Vertex(v));
        }
        return i;
    };
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& edge = top.m_tope[e];
        if (edge.m_topf_count != 1) continue;
        const ON_MeshFace& face = source.m_F[edge.m_topfi[0]];
        const int sides = face.IsQuad() ? 4 : 3;
        for (int k = 0; k < sides; ++k) {
            const int va = face.vi[k], vb = face.vi[(k + 1) % sides];
            const int ta = top.m_topv_map[va], tb = top.m_topv_map[vb];
            if (!((ta == edge.m_topvi[0] && tb == edge.m_topvi[1]) || (ta == edge.m_topvi[1] && tb == edge.m_topvi[0]))) continue;
            const int la = vertex(low, lower, va), lb = vertex(low, lower, vb);
            const int ub = vertex(up, upper, vb), ua = vertex(up, upper, va);
            walls.SetQuad(walls.m_F.Count(), la, lb, ub, ua);
            break;
        }
    }
    if (walls.m_F.Count()) unweldMesh(walls, 30, true);
    return walls;
}

}  // namespace

MeshOffsetResult offsetMesh(const ON_Mesh& mesh, double distance, bool solid, bool bothSides)
{
    MeshOffsetResult r;
    const double a = bothSides ? 0.5 * distance : distance, b = bothSides ? -0.5 * distance : 0.0;
    int fa = 0, fb = 0;
    ON_Mesh layerA = offsetMeshLayer(mesh, a, &fa);
    ON_Mesh layerB = bothSides ? offsetMeshLayer(mesh, b, &fb) : ON_Mesh(mesh);
    r.flipped = fa + fb;
    if (!solid) {
        r.meshes.push_back(std::move(layerA));
        if (bothSides) r.meshes.push_back(std::move(layerB));
        return r;
    }
    // Upper: further along the normals.
    ON_Mesh& upper = a >= b ? layerA : layerB;
    ON_Mesh& lower = a >= b ? layerB : layerA;
    ON_Mesh out(upper);
    ON_Mesh walls;
    if (!mesh.IsClosed()) walls = wallsBetween(mesh, lower, upper);
    lower.Flip();
    out.Append(lower);
    if (walls.m_F.Count()) out.Append(walls);
    freshNormals(out);
    if (meshSignedVolume(out) < 0) out.Flip();
    r.meshes.push_back(std::move(out));
    return r;
}

}  // namespace dn
