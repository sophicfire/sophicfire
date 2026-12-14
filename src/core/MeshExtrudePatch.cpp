// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "MeshExtrudePatch.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <set>

#include "core/MeshEditing.h"
#include "core/MeshHoles.h"
#include "core/MeshOffset.h"
#include "core/MeshPrimitives.h"
#include "core/MeshWeld.h"
#include "core/SubDNet.h"

namespace dn {

// ---------------------------------------------------------------- nets

MeshNet meshNetOf(const ON_Mesh& mesh)
{
    MeshNet net;
    const ON_MeshTopology& top = mesh.Topology();
    for (int t = 0; t < top.m_topv.Count(); ++t)
        net.pts.push_back(top.m_topv[t].m_v_count > 0 ? mesh.Vertex(top.m_topv[t].m_vi[0]) : ON_3dPoint::Origin);
    for (int f = 0; f < mesh.m_F.Count(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        std::vector<int> loop;
        for (int i = 0; i < (F.IsQuad() ? 4 : 3); ++i) {
            const int t = top.m_topv_map[F.vi[i]];
            if (loop.empty() || loop.back() != t) loop.push_back(t);
        }
        if (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
        net.faces.push_back(loop);
    }
    return net;
}

ON_Mesh meshOfNet(const MeshNet& net)
{
    ON_Mesh m;
    for (size_t i = 0; i < net.pts.size(); ++i) m.SetVertex(int(i), net.pts[i]);
    std::vector<std::vector<unsigned>> ngons;
    for (const auto& F : net.faces) {
        if (F.size() < 3) continue;
        const int f = m.m_F.Count();
        if (F.size() == 3) m.SetTriangle(f, F[0], F[1], F[2]);
        else if (F.size() == 4) m.SetQuad(f, F[0], F[1], F[2], F[3]);
        else {
            // A fan from the first corner (the faces of a net are convex enough for that), grouped as one ngon.
            std::vector<unsigned> fi;
            for (size_t i = 1; i + 1 < F.size(); ++i) {
                fi.push_back(unsigned(m.m_F.Count()));
                m.SetTriangle(m.m_F.Count(), F[0], F[i], F[i + 1]);
            }
            ngons.push_back(fi);
        }
    }
    for (const auto& fi : ngons) m.AddNgon(unsigned(fi.size()), fi.data());
    freshNormals(m);
    return m;
}

// ---------------------------------------------------------------- ExtrudeMesh

namespace {

SubDNet asSubDNet(const MeshNet& n)
{
    SubDNet s;
    s.pts = n.pts;
    s.faces = n.faces;
    return s;
}

MeshNet asMeshNet(const SubDNet& s)
{
    MeshNet n;
    n.pts = s.pts;
    n.faces = s.faces;
    return n;
}

// The mesh shown sharp where its faces meet at more than 60 degrees, smooth elsewhere.
ON_Mesh shaded(ON_Mesh m)
{
    unweldMesh(m, 60, true);
    return m;
}

}  // namespace

ExtrudeMeshResult extrudeMeshFaces(const ON_Mesh& mesh, const std::vector<int>& faces, double distance, const ON_3dVector& vector)
{
    ExtrudeMeshResult r;
    std::vector<int> picked;
    for (int f : faces)
        if (f >= 0 && f < mesh.m_F.Count()) picked.push_back(f);
    std::sort(picked.begin(), picked.end());
    picked.erase(std::unique(picked.begin(), picked.end()), picked.end());
    if (picked.empty()) {
        r.why = "Pick faces of the mesh to extrude.";
        return r;
    }
    const bool byVector = vector.IsValid() && !vector.IsZero();
    if (!byVector && std::abs(distance) < ON_ZERO_TOLERANCE) {
        r.why = "The distance must not be 0.";
        return r;
    }
    SubDNet net = asSubDNet(meshNetOf(mesh));
    std::string why;
    extrudeFaces(net, picked, distance, byVector ? vector : ON_3dVector::UnsetVector, &why);
    if (!why.empty()) {
        r.why = why;
        return r;
    }
    r.mesh = shaded(meshOfNet(asMeshNet(net)));
    r.ok = r.mesh.IsValid();
    if (!r.ok) r.why = "The extruded mesh could not be made.";
    return r;
}

ExtrudeMeshResult extrudeWholeMesh(const ON_Mesh& mesh, double distance, const ON_3dVector& vector, bool solid)
{
    ExtrudeMeshResult r;
    const bool byVector = vector.IsValid() && !vector.IsZero();
    if (!byVector && std::abs(distance) < ON_ZERO_TOLERANCE) {
        r.why = "The distance must not be 0.";
        return r;
    }
    if (mesh.m_F.Count() == 0) {
        r.why = "The mesh has no faces.";
        return r;
    }
    const bool closed = mesh.IsClosed();
    if (!byVector && (solid || closed)) {
        // Along the normals: a thickening, the faces moved the full distance.
        MeshOffsetResult o = offsetMesh(mesh, distance, true, false);
        if (o.meshes.size() != 1) {
            r.why = "The mesh could not be thickened.";
            return r;
        }
        r.mesh = std::move(o.meshes[0]);
        r.ok = true;
        return r;
    }
    if (byVector && closed) {
        r.why = "A closed mesh is extruded along its normals (Direction=Normal).";
        return r;
    }
    const MeshNet base = meshNetOf(mesh);
    SubDNet net = asSubDNet(base);
    std::vector<int> all(net.faces.size());
    for (size_t i = 0; i < all.size(); ++i) all[i] = int(i);
    std::string why;
    extrudeFaces(net, all, distance, byVector ? vector : ON_3dVector::UnsetVector, &why);
    if (!why.empty()) {
        r.why = why;
        return r;
    }
    if (solid) {
        // The mesh where it was, turned over: open-edge points are still there (the side faces start from them), the
        // others were moved, so they come again.
        std::set<int> rim;
        for (const auto& [e, n] : asSubDNet(base).edges())
            if (n == 1) rim.insert(e.first), rim.insert(e.second);
        std::map<int, int> again;
        for (size_t v = 0; v < base.pts.size(); ++v)
            if (!rim.count(int(v))) {
                again[int(v)] = int(net.pts.size());
                net.pts.push_back(base.pts[v]);
            }
        for (const auto& F : base.faces) {
            std::vector<int> back(F.rbegin(), F.rend());
            for (int& v : back)
                if (again.count(v)) v = again[v];
            net.faces.push_back(back);
        }
    }
    ON_Mesh m = meshOfNet(asMeshNet(net));
    if (solid && m.IsClosed() && meshSignedVolume(m) < 0) {
        m.Flip();
        freshNormals(m);
    }
    r.mesh = shaded(std::move(m));
    r.ok = r.mesh.IsValid();
    if (!r.ok) r.why = "The extruded mesh could not be made.";
    return r;
}

// ---------------------------------------------------------------- MeshPatch

namespace {

std::vector<ON_3dPoint> resample(const std::vector<ON_3dPoint>& pl, int n)
{
    std::vector<double> len{0};
    for (size_t i = 1; i < pl.size(); ++i) len.push_back(len.back() + pl[i].DistanceTo(pl[i - 1]));
    std::vector<ON_3dPoint> out;
    size_t k = 1;
    for (int i = 0; i <= n; ++i) {
        const double s = len.back() * i / n;
        while (k + 1 < pl.size() && len[k] < s) ++k;
        const double seg = len[k] - len[k - 1];
        const double t = seg > 0 ? std::clamp((s - len[k - 1]) / seg, 0.0, 1.0) : 0;
        out.push_back(pl[k - 1] + t * (pl[k] - pl[k - 1]));
    }
    return out;
}

ON_3dVector newell(const std::vector<ON_3dPoint>& ring)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < ring.size(); ++i) {
        const ON_3dPoint& a = ring[i];
        const ON_3dPoint& b = ring[(i + 1) % ring.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

}  // namespace

ON_Mesh meshPatch(const std::vector<std::vector<ON_3dPoint>>& pieces, int density, const ON_3dVector& up, std::string& why)
{
    std::vector<std::vector<ON_3dPoint>> left;
    for (const auto& p : pieces)
        if (!p.empty()) left.push_back(p);
    int curves = 0;
    for (const auto& p : left) curves += p.size() > 1 ? 1 : 0;
    if (left.size() < 3 && curves < (left.size() == 1 ? 1 : 2)) {
        why = "Pick curves or points that go round an area.";
        return {};
    }
    density = std::max(2, density);
    // The pieces end to end: each next the one with an end nearest the last point, turned to run on from it.
    std::vector<std::vector<ON_3dPoint>> chain{left[0]};
    left.erase(left.begin());
    while (!left.empty()) {
        const ON_3dPoint end = chain.back().back();
        size_t best = 0;
        bool rev = false;
        double d = std::numeric_limits<double>::max();
        for (size_t i = 0; i < left.size(); ++i) {
            if (left[i].front().DistanceTo(end) < d) d = left[i].front().DistanceTo(end), best = i, rev = false;
            if (left[i].back().DistanceTo(end) < d) d = left[i].back().DistanceTo(end), best = i, rev = true;
        }
        auto next = left[best];
        if (rev) std::reverse(next.begin(), next.end());
        chain.push_back(next);
        left.erase(left.begin() + long(best));
    }
    // A single closed curve: its points as the ring.
    MeshNet net;
    const bool fourSides = chain.size() == 4 && curves == 4;
    if (fourSides) {
        std::vector<std::vector<ON_3dPoint>> s;
        for (const auto& c : chain) s.push_back(resample(c, density));
        const int n = density;
        auto B = [&](int i) { return s[0][size_t(i)]; };
        auto R = [&](int j) { return s[1][size_t(j)]; };
        auto T = [&](int i) { return s[2][size_t(n - i)]; };
        auto L = [&](int j) { return s[3][size_t(n - j)]; };
        // Corners as the average of the two sides' ends there (they need not meet exactly).
        const ON_3dPoint c00 = 0.5 * (B(0) + L(0)), c10 = 0.5 * (B(n) + R(0)), c01 = 0.5 * (T(0) + L(n)), c11 = 0.5 * (T(n) + R(n));
        for (int j = 0; j <= n; ++j)
            for (int i = 0; i <= n; ++i) {
                const double u = double(i) / n, v = double(j) / n;
                ON_3dPoint p;
                if (j == 0) p = B(i);
                else if (j == n) p = T(i);
                else if (i == 0) p = L(j);
                else if (i == n) p = R(j);
                else
                    p = (1 - v) * B(i) + v * T(i) + (1 - u) * L(j) + u * R(j) -
                        ((1 - u) * (1 - v) * c00 + u * (1 - v) * c10 + (1 - u) * v * c01 + u * v * c11);
                net.pts.push_back(p);
            }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int a = j * (n + 1) + i;
                net.faces.push_back({a, a + 1, a + n + 2, a + n + 1});
            }
    } else {
        std::vector<ON_3dPoint> ring;
        for (const auto& c : chain)
            for (const ON_3dPoint& p : c)
                if (ring.empty() || ring.back().DistanceTo(p) > ON_ZERO_TOLERANCE) ring.push_back(p);
        if (ring.size() > 2 && ring.front().DistanceTo(ring.back()) <= ON_ZERO_TOLERANCE) ring.pop_back();
        if (ring.size() < 3) {
            why = "Pick curves or points that go round an area.";
            return {};
        }
        ring.push_back(ring.front());
        const int around = 4 * density;
        std::vector<ON_3dPoint> outer = resample(ring, around);
        outer.pop_back();
        ON_3dPoint c(0, 0, 0);
        for (const ON_3dPoint& p : outer) c += p;
        c = c / double(outer.size());
        const int rings = std::max(1, density / 2);
        // Ring k (0 the outer one) drawn in towards the middle; the middle point last.
        for (int k = 0; k < rings; ++k)
            for (int i = 0; i < around; ++i) net.pts.push_back(c + (1 - double(k) / rings) * (outer[size_t(i)] - c));
        const int mid = int(net.pts.size());
        net.pts.push_back(c);
        for (int k = 0; k + 1 < rings; ++k)
            for (int i = 0; i < around; ++i) {
                const int a = k * around + i, b = k * around + (i + 1) % around;
                net.faces.push_back({a, b, b + around, a + around});
            }
        for (int i = 0; i < around; ++i) net.faces.push_back({(rings - 1) * around + i, (rings - 1) * around + (i + 1) % around, mid});
        // Smoothed as a membrane: each inner point to the middle of its neighbours, the ring held.
        std::vector<std::set<int>> nb(net.pts.size());
        for (const auto& F : net.faces)
            for (size_t i = 0; i < F.size(); ++i) {
                nb[size_t(F[i])].insert(F[(i + 1) % F.size()]);
                nb[size_t(F[(i + 1) % F.size()])].insert(F[i]);
            }
        for (int it = 0; it < 60; ++it) {
            std::vector<ON_3dPoint> next = net.pts;
            for (size_t v = size_t(around); v < net.pts.size(); ++v) {
                ON_3dPoint s(0, 0, 0);
                for (int w : nb[v]) s += net.pts[size_t(w)];
                next[v] = s / double(nb[v].size());
            }
            net.pts = next;
        }
    }
    // Facing along `up` where they can.
    ON_3dVector n(0, 0, 0);
    for (const auto& F : net.faces) {
        std::vector<ON_3dPoint> loop;
        for (int v : F) loop.push_back(net.pts[size_t(v)]);
        n += newell(loop);
    }
    if (up.IsValid() && n * up < 0)
        for (auto& F : net.faces) std::reverse(F.begin(), F.end());
    ON_Mesh m = meshOfNet(net);
    if (!m.IsValid() || m.m_F.Count() == 0) {
        why = "The patch could not be made.";
        return {};
    }
    return m;
}

// ---------------------------------------------------------------- PatchSingleFace

int patchSingleFace(ON_Mesh& mesh, const MeshHole& hole)
{
    const int before = mesh.m_F.Count();
    const int added = fillMeshHole(mesh, hole);
    if (!added) return 0;
    std::vector<unsigned> fi;
    for (int f = before; f < mesh.m_F.Count(); ++f) fi.push_back(unsigned(f));
    if (fi.size() > 1) mesh.AddNgon(unsigned(fi.size()), fi.data());
    return added;
}

// ---------------------------------------------------------------- MatchMeshEdge

namespace {

ON_3dPoint closestOnSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, double* t = nullptr)
{
    ON_3dVector d = b - a;
    const double l2 = d * d;
    double s = l2 > 0 ? std::clamp(((p - a) * d) / l2, 0.0, 1.0) : 0;
    if (t) *t = s;
    return a + s * d;
}

struct Side {
    ON_Mesh* mesh = nullptr;
    MeshHole ring;
    std::vector<char> matched;      // per corner
    std::vector<char> segMatched;   // per segment (corner i to i+1)
    std::vector<ON_3dPoint> moved;  // per corner, where it goes
    size_t n() const { return ring.points.size(); }
    ON_3dPoint at(size_t i) const { return ring.points[i % n()]; }
};

// The nearest point to p on the matched segments of s (by its corners' places in `pts`), with the segment and where on
// it (0 to 1); false when it has none.
bool nearestOnMatched(const Side& s, const std::vector<ON_3dPoint>& pts, const ON_3dPoint& p, ON_3dPoint& q, size_t& seg,
                      double& t)
{
    double best = std::numeric_limits<double>::max();
    bool any = false;
    for (size_t i = 0; i < s.n(); ++i) {
        if (!s.segMatched[i]) continue;
        double u = 0;
        const ON_3dPoint c = closestOnSegment(p, pts[i], pts[(i + 1) % s.n()], &u);
        if (c.DistanceTo(p) < best) best = c.DistanceTo(p), q = c, seg = i, t = u, any = true;
    }
    return any;
}

double distanceToRing(const MeshHole& ring, const ON_3dPoint& p)
{
    double best = std::numeric_limits<double>::max();
    const size_t n = ring.points.size();
    for (size_t i = 0; i < n; ++i) best = std::min(best, closestOnSegment(p, ring.points[i], ring.points[(i + 1) % n]).DistanceTo(p));
    return best;
}

// Every vertex of the mesh at the corner's place moved there.
void moveCorner(ON_Mesh& m, const ON_3dPoint& from, const ON_3dPoint& to, double tol)
{
    for (int v = 0; v < m.m_V.Count(); ++v)
        if (m.Vertex(v).DistanceTo(from) <= tol) m.SetVertex(v, to);
}

// Points put into the edges of the ring's faces: face -> (edge's first corner place, last corner place) -> points
// along it from the first.
using Inserts = std::map<int, std::vector<std::pair<std::pair<ON_3dPoint, ON_3dPoint>, std::vector<std::pair<double, ON_3dPoint>>>>>;

int insertIntoFaces(ON_Mesh& m, const Inserts& ins, double tol)
{
    int added = 0;
    for (const auto& [f, edges] : ins) {
        const ON_MeshFace F = m.m_F[f];
        const int k = F.IsQuad() ? 4 : 3;
        std::vector<int> corners(F.vi, F.vi + k);
        std::vector<int> loop;
        std::vector<char> split(size_t(k), 0);  // the edge from corner i has points put in
        for (int i = 0; i < k; ++i) {
            loop.push_back(corners[size_t(i)]);
            const ON_3dPoint a = m.Vertex(corners[size_t(i)]), b = m.Vertex(corners[size_t((i + 1) % k)]);
            for (const auto& [ends, pts] : edges) {
                bool forward = ends.first.DistanceTo(a) <= tol && ends.second.DistanceTo(b) <= tol;
                bool backward = ends.first.DistanceTo(b) <= tol && ends.second.DistanceTo(a) <= tol;
                if (!forward && !backward) continue;
                auto sorted = pts;
                std::sort(sorted.begin(), sorted.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
                if (backward) std::reverse(sorted.begin(), sorted.end());
                for (const auto& [t, p] : sorted) {
                    const int v = appendVertexCopy(m, corners[size_t(i)]);
                    m.SetVertex(v, p);
                    loop.push_back(v);
                    ++added;
                    split[size_t(i)] = 1;
                }
            }
        }
        if (int(loop.size()) == k) continue;
        // A fan from a corner neither of whose edges was split; else from a new point in the middle.
        int apex = -1;
        for (int i = 0; i < k && apex < 0; ++i)
            if (!split[size_t(i)] && !split[size_t((i + k - 1) % k)]) apex = i;
        std::vector<std::array<int, 3>> tris;
        if (apex >= 0) {
            const auto start = std::find(loop.begin(), loop.end(), corners[size_t(apex)]);
            std::rotate(loop.begin(), start, loop.end());
            for (size_t i = 1; i + 1 < loop.size(); ++i) tris.push_back({loop[0], loop[i], loop[i + 1]});
        } else {
            ON_3dPoint c(0, 0, 0);
            for (int v : loop) c += m.Vertex(v);
            const int mid = appendVertexCopy(m, corners[0]);
            m.SetVertex(mid, c / double(loop.size()));
            for (size_t i = 0; i < loop.size(); ++i) tris.push_back({mid, loop[i], loop[(i + 1) % loop.size()]});
        }
        m.SetTriangle(f, tris[0][0], tris[0][1], tris[0][2]);
        for (size_t i = 1; i < tris.size(); ++i) m.SetTriangle(m.m_F.Count(), tris[i][0], tris[i][1], tris[i][2]);
    }
    return added;
}

}  // namespace

MatchMeshResult matchMeshEdges(ON_Mesh& a, const ON_3dPoint& atA, ON_Mesh& b, const ON_3dPoint& atB, MatchMeshMode mode,
                               double maxMove, double tol)
{
    MatchMeshResult r;
    if (!(maxMove > 0)) {
        r.why = "The distance must be more than 0.";
        return r;
    }
    Side s[2];
    s[0].mesh = &a;
    s[1].mesh = &b;
    const ON_3dPoint at[2] = {atA, atB};
    for (int k = 0; k < 2; ++k) {
        const auto rings = meshHoles(*s[k].mesh);
        const double size = s[k].mesh->BoundingBox().Diagonal().Length();
        const int h = holeNear(rings, at[k], std::max(10 * tol, 0.02 * size));
        if (h < 0) {
            r.why = k == 0 ? "The first pick is not on an open edge." : "The second pick is not on an open edge.";
            return r;
        }
        s[k].ring = rings[size_t(h)];
    }
    // Corners lying within maxMove of the other edge, and the stretches between two of them.
    for (int k = 0; k < 2; ++k) {
        Side& me = s[k];
        const Side& other = s[1 - k];
        me.matched.assign(me.n(), 0);
        for (size_t i = 0; i < me.n(); ++i) me.matched[i] = distanceToRing(other.ring, me.at(i)) <= maxMove;
        me.segMatched.assign(me.n(), 0);
        for (size_t i = 0; i < me.n(); ++i) me.segMatched[i] = me.matched[i] && me.matched[(i + 1) % me.n()];
        for (size_t i = 0; i < me.n(); ++i)
            if (me.matched[i] && !me.segMatched[i] && !me.segMatched[(i + me.n() - 1) % me.n()]) me.matched[i] = 0;
    }
    int segs[2] = {0, 0};
    for (int k = 0; k < 2; ++k)
        for (char c : s[k].segMatched) segs[k] += c;
    if (!segs[0] || !segs[1]) {
        r.why = "The edges are further apart than the distance (Distance option).";
        return r;
    }
    // Where each matched corner goes.
    for (int k = 0; k < 2; ++k) {
        Side& me = s[k];
        const Side& other = s[1 - k];
        me.moved = me.ring.points;
        for (size_t i = 0; i < me.n(); ++i) {
            if (!me.matched[i]) continue;
            ON_3dPoint q;
            size_t seg = 0;
            double t = 0;
            if (!nearestOnMatched(other, other.ring.points, me.at(i), q, seg, t)) continue;
            if (mode == MatchMeshMode::ToFirst) me.moved[i] = k == 0 ? me.at(i) : q;
            else me.moved[i] = 0.5 * (me.at(i) + q);
        }
    }
    // A corner close to one of the other side's corners goes exactly there (they are welded as one).
    for (size_t i = 0; i < s[1].n(); ++i) {
        if (!s[1].matched[i]) continue;
        for (size_t j = 0; j < s[0].n(); ++j)
            if (s[0].matched[j] && s[0].moved[j].DistanceTo(s[1].moved[i]) <= 10 * tol) s[1].moved[i] = s[0].moved[j];
    }
    // Each side gets the other's corners into its edges (where it has no corner at that place already).
    Inserts ins[2];
    for (int k = 0; k < 2; ++k) {
        const Side& me = s[k];
        const Side& other = s[1 - k];
        for (size_t j = 0; j < other.n(); ++j) {
            if (!other.matched[j]) continue;
            const ON_3dPoint x = other.moved[j];
            ON_3dPoint q;
            size_t seg = 0;
            double t = 0;
            if (!nearestOnMatched(me, me.moved, x, q, seg, t)) continue;
            const ON_3dPoint p0 = me.moved[seg], p1 = me.moved[(seg + 1) % me.n()];
            if (x.DistanceTo(p0) <= 10 * tol || x.DistanceTo(p1) <= 10 * tol) continue;
            // Faces are matched by the edge's ends as they are after the move.
            const int face = me.ring.faces[seg];
            auto& list = ins[k][face];
            auto it = std::find_if(list.begin(), list.end(), [&](const auto& e) {
                return e.first.first.DistanceTo(p0) <= tol && e.first.second.DistanceTo(p1) <= tol;
            });
            if (it == list.end()) {
                list.push_back({{p0, p1}, {}});
                it = list.end() - 1;
            }
            it->second.push_back({t, x});
        }
    }
    for (int k = 0; k < 2; ++k) {
        for (size_t i = 0; i < s[k].n(); ++i)
            if (s[k].matched[i] && s[k].moved[i].DistanceTo(s[k].at(i)) > 0) {
                moveCorner(*s[k].mesh, s[k].at(i), s[k].moved[i], 0.1 * tol);
                ++r.moved;
            }
    }
    for (int k = 0; k < 2; ++k) {
        r.inserted += insertIntoFaces(*s[k].mesh, ins[k], 10 * tol);
        freshNormals(*s[k].mesh);
    }
    r.ok = true;
    return r;
}

// ---------------------------------------------------------------- ExtractControlPolygon

ON_Mesh controlPolygonMesh(const ON_SubD& subd)
{
    const SubDNet net = subdNet(subd);
    MeshNet m;
    m.pts = net.pts;
    m.faces = net.faces;
    return meshOfNet(m);
}

}  // namespace dn
