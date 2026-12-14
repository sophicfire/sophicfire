// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshHoles.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

#include "core/Measure.h"
#include "core/MeshEditing.h"

namespace dn {

namespace {

// A naked edge, in the direction a face filling the hole goes along it (against the face it belongs to).
struct HoleEdge {
    int fromT = 0, toT = 0;  // topology vertices (places)
    int fromV = 0, toV = 0;  // the face's mesh vertices there
    int face = 0;
};

ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n = ON_3dVector::ZeroVector;
    const size_t k = p.size();
    for (size_t i = 0; i < k; ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % k];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b)
{
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// Whether segments ab and cd cross at a point inside both (touching at an end does not count).
bool properlyCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d, double eps)
{
    const double d1 = cross2(a, b, c), d2 = cross2(a, b, d), d3 = cross2(c, d, a), d4 = cross2(c, d, b);
    return ((d1 > eps && d2 < -eps) || (d1 < -eps && d2 > eps)) && ((d3 > eps && d4 < -eps) || (d3 < -eps && d4 > eps));
}

// Ear clipping of a ring going round anticlockwise; triangles as index triples. False when no ear can be found.
bool earClip(const std::vector<ON_2dPoint>& p, std::vector<std::array<int, 3>>& out)
{
    const int n = int(p.size());
    ON_2dPoint lo = p[0], hi = p[0];
    for (const auto& q : p) {
        lo.x = std::min(lo.x, q.x), lo.y = std::min(lo.y, q.y);
        hi.x = std::max(hi.x, q.x), hi.y = std::max(hi.y, q.y);
    }
    const double size = std::max(hi.x - lo.x, hi.y - lo.y);
    const double eps = 1e-12 * size * size, near = 1e-9 * size;
    // The ring must not cross itself.
    for (int i = 0; i < n; ++i)
        for (int j = i + 2; j < n; ++j) {
            if (i == 0 && j == n - 1) continue;
            if (properlyCross(p[size_t(i)], p[size_t(i + 1)], p[size_t(j)], p[size_t((j + 1) % n)], eps)) return false;
        }
    std::vector<int> ring(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) ring[size_t(i)] = i;
    auto same = [&](int a, int b) { return p[size_t(a)].DistanceTo(p[size_t(b)]) <= near; };
    auto inside = [&](const ON_2dPoint& q, int a, int b, int c) {
        return cross2(p[size_t(a)], p[size_t(b)], q) >= -eps && cross2(p[size_t(b)], p[size_t(c)], q) >= -eps &&
               cross2(p[size_t(c)], p[size_t(a)], q) >= -eps;
    };
    // The smallest angle of a triangle on the plane: the better shaped ear is cut first.
    auto shape = [&](int a, int b, int c) {
        const ON_2dPoint &A = p[size_t(a)], &B = p[size_t(b)], &C = p[size_t(c)];
        auto angle = [](const ON_2dPoint& o, const ON_2dPoint& x, const ON_2dPoint& y) {
            ON_2dVector u = x - o, v = y - o;
            if (!u.Unitize() || !v.Unitize()) return 0.0;
            return std::acos(std::clamp(u * v, -1.0, 1.0));
        };
        return std::min({angle(A, B, C), angle(B, C, A), angle(C, A, B)});
    };
    size_t start = 0;
    while (ring.size() > 3) {
        const size_t m = ring.size();
        // Long rings take the first ear found (looking at every ear each time would grow as the cube of the length).
        const bool choose = m <= 400;
        long best = -1;
        double bestShape = -1;
        for (int strict = 1; strict >= 0 && best < 0; --strict)
            for (size_t k = 0; k < m && (choose || best < 0); ++k) {
                const size_t i = (start + k) % m;
                const int a = ring[(i + m - 1) % m], b = ring[i], c = ring[(i + 1) % m];
                const double turn = cross2(p[size_t(a)], p[size_t(b)], p[size_t(c)]);
                if (strict ? turn <= eps : turn < -eps) continue;
                bool ear = true;
                for (size_t j = 0; j < m && ear; ++j) {
                    const int q = ring[j];
                    if (q == a || q == b || q == c || same(q, a) || same(q, b) || same(q, c)) continue;
                    if (inside(p[size_t(q)], a, b, c)) ear = false;
                }
                if (!ear) continue;
                const double sh = strict ? shape(a, b, c) : 0;
                if (sh > bestShape) {
                    bestShape = sh;
                    best = long(i);
                }
            }
        if (best < 0) return false;
        const size_t i = size_t(best);
        // Flat only when no other way was left (it keeps the ring closed).
        out.push_back({ring[(i + m - 1) % m], ring[i], ring[(i + 1) % m]});
        ring.erase(ring.begin() + std::ptrdiff_t(i));
        start = i;
    }
    out.push_back({ring[0], ring[1], ring[2]});
    return true;
}

// Adds the hole's fill faces without working the normals out; returns the faces added (0: could not be cut).
int addFill(ON_Mesh& m, const MeshHole& hole)
{
    const int n = int(hole.points.size());
    if (n < 3) return 0;
    ON_3dVector normal = newell(hole.points);
    if (!normal.Unitize()) return 0;
    ON_3dVector c = ON_3dVector::ZeroVector;
    for (const auto& q : hole.points) c += ON_3dVector(q);
    const ON_Plane plane(ON_3dPoint(c / n), normal);
    std::vector<ON_2dPoint> flat;
    for (const auto& q : hole.points) {
        const ON_3dVector d = q - plane.origin;
        flat.emplace_back(d * plane.xaxis, d * plane.yaxis);
    }
    std::vector<std::array<int, 3>> tris;
    if (!earClip(flat, tris) || tris.empty()) return 0;
    // At each corner the vertex the faces round it use there: the fill is welded to the rim (batch 32A; a copy at sharp
    // corners added vertices and left the fill a separate piece of the mesh).
    std::vector<int> vertex(hole.vertices.begin(), hole.vertices.end());
    for (const auto& t : tris) {
        ON_MeshFace f;
        f.vi[0] = vertex[size_t(t[0])], f.vi[1] = vertex[size_t(t[1])], f.vi[2] = f.vi[3] = vertex[size_t(t[2])];
        m.m_F.Append(f);
    }
    return int(tris.size());
}

}  // namespace

std::vector<MeshHole> meshHoles(const ON_Mesh& m)
{
    std::vector<MeshHole> holes;
    const int nf = m.m_F.Count();
    if (!nf) return holes;
    const ON_MeshTopology& top = m.Topology();
    auto place = [&](int v) { return top.m_topv_map[v]; };
    struct Side {
        int face, from, to;
    };
    std::map<std::pair<int, int>, std::vector<Side>> sides;
    for (int fi = 0; fi < nf; ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        if (!f.IsValid(m.m_V.Count())) continue;
        const int k = f.IsQuad() ? 4 : 3;
        for (int s = 0; s < k; ++s) {
            const int a = f.vi[s], b = f.vi[(s + 1) % k];
            const int ta = place(a), tb = place(b);
            if (ta == tb) continue;
            sides[{std::min(ta, tb), std::max(ta, tb)}].push_back({fi, a, b});
        }
    }
    std::vector<HoleEdge> edges;
    std::multimap<int, int> leaving;  // place -> hole edges starting there
    for (const auto& [key, s] : sides) {
        if (s.size() != 1) continue;
        HoleEdge e;
        e.fromV = s[0].to, e.toV = s[0].from, e.face = s[0].face;
        e.fromT = place(e.fromV), e.toT = place(e.toV);
        leaving.emplace(e.fromT, int(edges.size()));
        edges.push_back(e);
    }
    std::vector<char> used(edges.size(), 0);
    for (size_t e0 = 0; e0 < edges.size(); ++e0) {
        if (used[e0]) continue;
        MeshHole h;
        std::vector<int> faces, arrive;
        int cur = int(e0);
        bool closed = false;
        for (;;) {
            used[size_t(cur)] = 1;
            const HoleEdge& e = edges[size_t(cur)];
            h.vertices.push_back(e.fromV);
            h.points.push_back(m.Vertex(e.fromV));
            faces.push_back(e.face);
            arrive.push_back(e.toV);  // the next corner's, moved round below
            if (e.toT == edges[e0].fromT) {
                closed = true;
                break;
            }
            int next = -1;
            for (auto [it, end] = leaving.equal_range(e.toT); it != end; ++it)
                if (!used[size_t(it->second)]) {
                    next = it->second;
                    break;
                }
            if (next < 0) break;
            cur = next;
        }
        if (!closed || h.points.size() < 3) continue;
        h.faces = std::move(faces);
        h.arriving.assign(arrive.size(), 0);
        for (size_t i = 0; i < arrive.size(); ++i) h.arriving[(i + 1) % arrive.size()] = arrive[i];
        for (size_t i = 0; i < h.points.size(); ++i) h.length += h.points[i].DistanceTo(h.points[(i + 1) % h.points.size()]);
        h.area = newell(h.points).Length() / 2;
        holes.push_back(std::move(h));
    }
    return holes;
}

int outerBoundary(const ON_Mesh& m, const std::vector<MeshHole>& holes, double outerShare)
{
    if (holes.empty()) return -1;
    int best = 0;
    for (int i = 1; i < int(holes.size()); ++i)
        if (holes[size_t(i)].area > holes[size_t(best)].area) best = i;
    return holes[size_t(best)].area >= outerShare * meshArea(m) ? best : -1;
}

int fillMeshHole(ON_Mesh& m, const MeshHole& hole)
{
    const int added = addFill(m, hole);
    if (added) freshNormals(m);
    return added;
}

FillHolesResult fillMeshHoles(ON_Mesh& m, bool fillOuter)
{
    FillHolesResult r;
    const std::vector<MeshHole> holes = meshHoles(m);
    const int outer = outerBoundary(m, holes);
    for (int i = 0; i < int(holes.size()); ++i) {
        if (i == outer && !fillOuter) {
            ++r.left;
            continue;
        }
        if (const int added = addFill(m, holes[size_t(i)])) {
            ++r.filled;
            r.faces += added;
        } else {
            ++r.skipped;
            ++r.left;
        }
    }
    if (r.filled) freshNormals(m);
    return r;
}

int holeNear(const std::vector<MeshHole>& holes, const ON_3dPoint& p, double tol)
{
    int best = -1;
    double bestD = tol;
    for (int i = 0; i < int(holes.size()); ++i) {
        const auto& pts = holes[size_t(i)].points;
        for (size_t k = 0; k < pts.size(); ++k) {
            const ON_Line seg(pts[k], pts[(k + 1) % pts.size()]);
            double t = 0;
            seg.ClosestPointTo(p, &t);
            const double d = p.DistanceTo(seg.PointAt(std::clamp(t, 0.0, 1.0)));
            if (d <= bestD) {
                bestD = d;
                best = i;
            }
        }
    }
    return best;
}

ON_PolylineCurve holeCurve(const MeshHole& hole)
{
    ON_Polyline pl;
    for (const auto& p : hole.points) pl.Append(p);
    if (!hole.points.empty()) pl.Append(hole.points.front());
    return ON_PolylineCurve(pl);
}

}  // namespace dn
