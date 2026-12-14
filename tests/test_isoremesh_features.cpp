// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39W2 (docs/commands/batch39_plan.md): even triangles that keep the hard edges, and QuadRemesh evening out a
// CAD-like input (long thin fans) before it lays out its quads.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

#include "core/IsoRemesh.h"
#include "core/QuadRemesh.h"
#include "core/VoxelField.h"
#include "testing.h"

namespace {

using P = ON_3dPoint;

// A box as a CAD mesher writes it: each side a fan of thin triangles (from its middle to points along its edges,
// `n` an edge), points shared.
ON_Mesh fanBox(double sx, double sy, double sz, int n)
{
    ON_Mesh m;
    std::map<std::array<long, 3>, int> at;
    auto vid = [&](const P& p) {
        const std::array<long, 3> k{std::lround(p.x * 1e6), std::lround(p.y * 1e6), std::lround(p.z * 1e6)};
        auto it = at.find(k);
        if (it != at.end()) return it->second;
        const int i = m.m_V.Count();
        m.SetVertex(i, p);
        at[k] = i;
        return i;
    };
    // A side: corner o, edges u and v (o + u + v the far corner), outward normal u x v; a fan from its middle to its rim,
    // each edge of the rim in `n` pieces (so the sides meet point to point).
    auto side = [&](const P& o, const ON_3dVector& u, const ON_3dVector& v) {
        std::vector<P> rim;  // o, o + u, o + u + v, o + v, round
        for (int i = 0; i < n; ++i) rim.push_back(o + u * (double(i) / n));
        for (int i = 0; i < n; ++i) rim.push_back(o + u + v * (double(i) / n));
        for (int i = n; i > 0; --i) rim.push_back(o + v + u * (double(i) / n));
        for (int i = n; i > 0; --i) rim.push_back(o + v * (double(i) / n));
        const int c = vid(o + 0.5 * (u + v));
        for (size_t i = 0; i < rim.size(); ++i) m.SetTriangle(m.m_F.Count(), c, vid(rim[i]), vid(rim[(i + 1) % rim.size()]));
    };
    const ON_3dVector X(sx, 0, 0), Y(0, sy, 0), Z(0, 0, sz);
    side(P(0, 0, 0), Y, X);              // bottom, normal -z
    side(P(0, 0, sz), X, Y);             // top
    side(P(0, 0, 0), X, Z);              // front, normal -y
    side(P(0, sy, 0), Z, X);             // back
    side(P(0, 0, 0), Z, Y);              // left, normal -x
    side(P(sx, 0, 0), Y, Z);             // right
    return m;
}

double smallestAngleDeg(const P& a, const P& b, const P& c)
{
    const double ab = a.DistanceTo(b), bc = b.DistanceTo(c), ca = c.DistanceTo(a);
    const double lo = std::min({ab, bc, ca}), hi = std::max({ab, bc, ca}), mid = ab + bc + ca - lo - hi;
    const double twice = ON_CrossProduct(b - a, c - a).Length();
    return std::asin(std::clamp(twice / (hi * mid), 0.0, 1.0)) * 180 / ON_PI;
}

// Distance from p to the box's surface.
double offBox(const P& p, double sx, double sy, double sz)
{
    const double d[3] = {std::min(std::abs(p.x), std::abs(p.x - sx)), std::min(std::abs(p.y), std::abs(p.y - sy)),
                         std::min(std::abs(p.z), std::abs(p.z - sz))};
    return std::min({d[0], d[1], d[2]});
}

}  // namespace

TEST(isoremesh_features_keep_box_edges)
{
    const double sx = 4, sy = 3, sz = 2;
    const ON_Mesh box = fanBox(sx, sy, sz, 12);
    dn::IsoRemeshSettings s;
    s.length = 0.25;
    s.featureAngle = 30;
    const dn::TriangleTree tree(dn::trianglesOfMeshes({&box}));
    s.project = [&tree](const P& p) { return tree.nearest(p).point; };
    ON_Mesh out = dn::isotropicRemesh(box, s);
    CHECK(out.m_F.Count() > 500);
    // Every corner still a point of it, every point still on the box.
    int corners = 0;
    double worstOff = 0;
    for (int i = 0; i < out.m_V.Count(); ++i) {
        const P p = out.Vertex(i);
        worstOff = std::max(worstOff, offBox(p, sx, sy, sz));
        bool corner = true;
        for (double c : {p.x / sx, p.y / sy, p.z / sz}) corner = corner && (std::abs(c) < 1e-9 || std::abs(c - 1) < 1e-9);
        corners += corner;
    }
    CHECK(corners == 8);
    CHECK(worstOff < 1e-6);
    // The hard edges: as long together as the box's twelve edges, each piece on one of them.
    out.DestroyTopology();
    const ON_MeshTopology& top = out.Topology();
    double hardLength = 0;
    int offEdge = 0;
    for (int e = 0; e < top.m_tope.Count(); ++e) {
        const ON_MeshTopologyEdge& E = top.m_tope[e];
        if (E.m_topf_count != 2) continue;
        const ON_MeshFace &f0 = out.m_F[E.m_topfi[0]], &f1 = out.m_F[E.m_topfi[1]];
        ON_3dVector n0 = ON_CrossProduct(out.Vertex(f0.vi[1]) - out.Vertex(f0.vi[0]), out.Vertex(f0.vi[2]) - out.Vertex(f0.vi[0]));
        ON_3dVector n1 = ON_CrossProduct(out.Vertex(f1.vi[1]) - out.Vertex(f1.vi[0]), out.Vertex(f1.vi[2]) - out.Vertex(f1.vi[0]));
        if (!n0.Unitize() || !n1.Unitize() || n0 * n1 > 0.5) continue;
        const P a = top.TopVertexPoint(E.m_topvi[0]);
        const P b = top.TopVertexPoint(E.m_topvi[1]);
        hardLength += a.DistanceTo(b);
        // On a box edge: two of the coordinates at a side.
        const P mid = 0.5 * (a + b);
        int atSide = 0;
        for (auto [v, size] : {std::pair{mid.x, sx}, std::pair{mid.y, sy}, std::pair{mid.z, sz}})
            atSide += std::abs(v) < 1e-6 || std::abs(v - size) < 1e-6;
        offEdge += atSide < 2;
    }
    std::printf("  fan box evened: %d triangles, hard edges %.4f long (box %.1f), %d off an edge\n", out.m_F.Count(), hardLength,
                4 * (sx + sy + sz), offEdge);
    CHECK(std::abs(hardLength - 4 * (sx + sy + sz)) < 1e-6);
    CHECK(offEdge == 0);
    // Even: hardly any area in thin triangles (the input: almost all of it).
    double area = 0, thin = 0;
    for (int f = 0; f < out.m_F.Count(); ++f) {
        const ON_MeshFace& F = out.m_F[f];
        const P a = out.Vertex(F.vi[0]), b = out.Vertex(F.vi[1]), c = out.Vertex(F.vi[2]);
        const double t = ON_CrossProduct(b - a, c - a).Length();
        area += t;
        if (smallestAngleDeg(a, b, c) < 25) thin += t;
    }
    CHECK(thin / area < 0.02);
}

TEST(isoremesh_features_off_is_as_before)
{
    // No featureAngle: the box's corners and edges are not held (only open edges are), as VoxelRemesh has always had it;
    // the same input twice gives the same mesh.
    const ON_Mesh box = fanBox(4, 3, 2, 6);
    dn::IsoRemeshSettings s;
    s.length = 0.3;
    const ON_Mesh a = dn::isotropicRemesh(box, s), b = dn::isotropicRemesh(box, s);
    CHECK(a.m_V.Count() == b.m_V.Count() && a.m_F.Count() == b.m_F.Count());
    bool same = a.m_V.Count() == b.m_V.Count();
    for (int i = 0; same && i < a.m_V.Count(); ++i) same = a.Vertex(i) == b.Vertex(i);
    CHECK(same);
}

TEST(isoremesh_features_quadremesh_fan_box)
{
    // A CAD-like box (every side a fan of thin triangles): evened out first, its quads are square and its twelve edges
    // and eight corners kept.
    const double sx = 40, sy = 30, sz = 20;
    const ON_Mesh box = fanBox(sx, sy, sz, 16);
    dn::QuadRemeshSettings s;
    s.targetQuads = 600;
    s.detectHardEdges = true;
    const dn::QuadRemeshResult r = dn::quadRemesh(box, s);
    CHECK(r.ok);
    std::printf("  fan box: %d faces, %d quads, %d corners, %d creases\n", int(r.faces.size()), r.quads, int(r.corners.size()),
                int(r.creases.size()));
    CHECK(r.quads > 450 && r.quads < 800);
    CHECK(r.triangles + r.others <= 4);
    CHECK(r.corners.size() == 8);
    // Crease edges cover the box's edges.
    double creased = 0;
    int offBoxEdge = 0;
    for (const auto& [x, y] : r.creases) {
        const P &p = r.pts[size_t(x)], &q = r.pts[size_t(y)];
        creased += p.DistanceTo(q);
        const P mid = 0.5 * (p + q);
        int atSide = 0;
        for (auto [v, size] : {std::pair{mid.x, sx}, std::pair{mid.y, sy}, std::pair{mid.z, sz}})
            atSide += std::abs(v) < 1e-6 * size || std::abs(v - size) < 1e-6 * size;
        if (atSide < 2) {
            ++offBoxEdge;
            if (offBoxEdge < 6) std::printf("    crease off the box's edges: %.3f %.3f %.3f - %.3f %.3f %.3f\n", p.x, p.y, p.z, q.x, q.y, q.z);
        }
    }
    CHECK(offBoxEdge == 0);
    std::printf("  fan box: creases %.3f long (box %.1f)\n", creased, 4 * (sx + sy + sz));
    CHECK(std::abs(creased - 4 * (sx + sy + sz)) < 0.01 * 4 * (sx + sy + sz));
    // Square quads: the corners' angles near 90 degrees.
    double off = 0;
    int n = 0;
    for (const auto& f : r.faces) {
        if (f.size() != 4) continue;
        for (size_t k = 0; k < 4; ++k) {
            ON_3dVector u = r.pts[size_t(f[(k + 1) % 4])] - r.pts[size_t(f[k])], v = r.pts[size_t(f[(k + 3) % 4])] - r.pts[size_t(f[k])];
            if (!u.Unitize() || !v.Unitize()) continue;
            off += std::abs(std::acos(std::clamp(u * v, -1.0, 1.0)) * 180 / ON_PI - 90);
            ++n;
        }
    }
    std::printf("  fan box: angles off 90 by %.2f degrees on average\n", n ? off / n : -1.0);
    CHECK(n > 0 && off / n < 6);
}
