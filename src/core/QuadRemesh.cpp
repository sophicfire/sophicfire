// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh (docs/commands/remesh_ngons.md). See QuadRemesh.h for the way it works.
#include "core/QuadRemesh.h"
#include "SameRandom.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <atomic>
#include <cstdlib>
#include <thread>
#include <map>
#include <numeric>
#include <optional>
#include <queue>
#include <random>
#include <unordered_map>
#include <unordered_set>
#include <condition_variable>
#include <mutex>
#if defined(__APPLE__)
#include <mach/mach.h>
#elif defined(__linux__)
#include <unistd.h>
#elif defined(_WIN32)
#include "core/WinPosix.h"
#endif

#include "core/Interrupt.h"
#include "core/IsoRemesh.h"
#include "core/Meshing.h"
#include "core/MeshReduce.h"
#include "core/MeshWeld.h"
#include "core/QuadParam.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/VoxelField.h"
#include "core/VoxelRemesh.h"

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

inline double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline V3 vec(const P3& p) { return V3(p.x, p.y, p.z); }
inline V3 unit(const V3& v)
{
    const double l = v.Length();
    return l > 1e-300 ? v / l : V3(0, 0, 0);
}
// Card 54-FIX: a triangle whose three points lie on a line (a generated chair's symmetric layout: one point between
// the other two on a rail's edge) is dropped with its middle point put into the face across its long side, so the two
// short sides keep a face on each side and the surface stays closed (dropping it alone left a slit for the SubD).
void splitLineTriangles(const std::vector<P3>& pts, std::vector<std::vector<int>>& faces, std::set<std::pair<int, int>>& creases)
{
    std::map<std::pair<int, int>, int> dirFace;
    for (size_t f = 0; f < faces.size(); ++f)
        for (size_t a = 0; a < faces[f].size(); ++a) dirFace[{faces[f][a], faces[f][(a + 1) % faces[f].size()]}] = int(f);
    std::vector<char> drop(faces.size(), 0);
    for (size_t f = 0; f < faces.size(); ++f) {
        const auto& F = faces[f];
        if (F.size() != 3 || F[0] == F[1] || F[1] == F[2] || F[2] == F[0]) continue;
        double len[3], perim = 0;
        for (int k = 0; k < 3; ++k) perim += len[k] = pts[size_t(F[size_t(k)])].DistanceTo(pts[size_t(F[size_t((k + 1) % 3)])]);
        const V3 nw = cross(pts[size_t(F[1])] - pts[size_t(F[0])], pts[size_t(F[2])] - pts[size_t(F[0])]);
        if (nw.Length() * 0.5 > 1e-6 * perim * perim) continue;
        const int k = len[0] >= len[1] && len[0] >= len[2] ? 0 : len[1] >= len[2] ? 1 : 2;
        const int a = F[size_t(k)], c = F[size_t((k + 1) % 3)], m = F[size_t((k + 2) % 3)];
        const auto it = dirFace.find({c, a});
        if (it == dirFace.end() || drop[size_t(it->second)] || size_t(it->second) == f) continue;
        const int g = it->second;
        auto& G = faces[size_t(g)];
        if (std::find(G.begin(), G.end(), m) != G.end()) continue;
        const auto at = std::find(G.begin(), G.end(), c);
        if (G[size_t((at - G.begin() + 1) % std::ptrdiff_t(G.size()))] != a) continue;
        G.insert(at + 1, m);
        drop[f] = 1;
        dirFace.erase({c, a});
        dirFace[{c, m}] = dirFace[{m, a}] = g;
        if (creases.erase(SubDNet::key(a, c))) creases.insert(SubDNet::key(a, m)), creases.insert(SubDNet::key(m, c));
    }
    std::vector<std::vector<int>> rest;
    for (size_t f = 0; f < faces.size(); ++f)
        if (!drop[f]) rest.push_back(std::move(faces[f]));
    faces.swap(rest);
}

// Some direction across n.
V3 anyAcross(const V3& n)
{
    const V3 a = std::abs(n.x) < 0.6 ? V3(1, 0, 0) : V3(0, 1, 0);
    return unit(cross(n, a));
}
// d laid into the plane across n, of length 1 (some direction across n when d runs along n).
V3 across(const V3& d, const V3& n)
{
    V3 t = d - n * dot(n, d);
    const double l = t.Length();
    return l > 1e-12 ? t / l : anyAcross(n);
}

std::uint64_t key(int a, int b)
{
    if (a > b) std::swap(a, b);
    return (std::uint64_t(unsigned(a)) << 32) | unsigned(b);
}

struct TriMesh {
    std::vector<P3> V;
    std::vector<std::array<int, 3>> F;
};

// Triangles with the points at one place shared (quads cut along their shorter diagonal); faces without area dropped.
TriMesh trianglesOf(const ON_Mesh& m)
{
    TriMesh T;
    const ON_MeshTopology& top = m.Topology();
    T.V.reserve(size_t(top.m_topv.Count()));
    for (int t = 0; t < top.m_topv.Count(); ++t)
        T.V.push_back(top.m_topv[t].m_v_count > 0 ? m.Vertex(top.m_topv[t].m_vi[0]) : P3::Origin);
    auto add = [&](int a, int b, int c) {
        if (a == b || b == c || a == c) return;
        if (cross(T.V[size_t(b)] - T.V[size_t(a)], T.V[size_t(c)] - T.V[size_t(a)]).Length() <= 1e-300) return;
        T.F.push_back({a, b, c});
    };
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        int v[4];
        for (int i = 0; i < 4; ++i) v[i] = top.m_topv_map[F.vi[i]];
        if (!F.IsQuad()) {
            add(v[0], v[1], v[2]);
            continue;
        }
        if (T.V[size_t(v[0])].DistanceTo(T.V[size_t(v[2])]) <= T.V[size_t(v[1])].DistanceTo(T.V[size_t(v[3])])) {
            add(v[0], v[1], v[2]);
            add(v[0], v[2], v[3]);
        } else {
            add(v[0], v[1], v[3]);
            add(v[1], v[2], v[3]);
        }
    }
    return T;
}

ON_Mesh meshOf(const TriMesh& T)
{
    ON_Mesh m(int(T.F.size()), int(T.V.size()), false, false);
    for (size_t i = 0; i < T.V.size(); ++i) m.SetVertex(int(i), T.V[i]);
    for (size_t f = 0; f < T.F.size(); ++f) m.SetTriangle(int(f), T.F[f][0], T.F[f][1], T.F[f][2]);
    return m;
}

double areaOf(const TriMesh& T)
{
    double a = 0;
    for (const auto& f : T.F) a += 0.5 * cross(T.V[size_t(f[1])] - T.V[size_t(f[0])], T.V[size_t(f[2])] - T.V[size_t(f[0])]).Length();
    return a;
}

// Edges longer than maxLen halved (the faces on either side cut through the new point) until none is.
bool refine(TriMesh& T, double maxLen, const std::function<bool()>& go)
{
    const double max2 = maxLen * maxLen;
    for (int pass = 0; pass < 400; ++pass) {
        if (go && !go()) return false;
        std::unordered_map<std::uint64_t, std::array<int, 2>> faces;
        faces.reserve(T.F.size() * 2);
        std::vector<std::pair<double, std::uint64_t>> longEdges;
        for (size_t f = 0; f < T.F.size(); ++f)
            for (int k = 0; k < 3; ++k) {
                const int a = T.F[f][size_t(k)], b = T.F[f][size_t((k + 1) % 3)];
                auto [it, fresh] = faces.try_emplace(key(a, b), std::array<int, 2>{int(f), -1});
                if (!fresh) {
                    it->second[1] = int(f);
                    continue;
                }
                const double l2 = T.V[size_t(a)].DistanceToSquared(T.V[size_t(b)]);
                if (l2 > max2) longEdges.emplace_back(l2, key(a, b));
            }
        if (longEdges.empty()) return true;
        std::sort(longEdges.begin(), longEdges.end(), [](auto& x, auto& y) { return x.first > y.first; });
        std::vector<char> touched(T.F.size(), 0);
        for (const auto& [l2, k] : longEdges) {
            const auto& fs = faces[k];
            if ((fs[0] >= 0 && touched[size_t(fs[0])]) || (fs[1] >= 0 && touched[size_t(fs[1])])) continue;
            const int a = int(k >> 32), b = int(k & 0xffffffffu);
            const int m = int(T.V.size());
            T.V.push_back(0.5 * (T.V[size_t(a)] + T.V[size_t(b)]));
            for (int f : fs) {
                if (f < 0) continue;
                auto F = T.F[size_t(f)];
                // Turn the face so it runs p -> q along the edge, r the third corner.
                int r0 = 0;
                while (!((F[size_t(r0)] == a || F[size_t(r0)] == b) && (F[size_t((r0 + 1) % 3)] == a || F[size_t((r0 + 1) % 3)] == b))) ++r0;
                const int p = F[size_t(r0)], q = F[size_t((r0 + 1) % 3)], r = F[size_t((r0 + 2) % 3)];
                T.F[size_t(f)] = {p, m, r};
                T.F.push_back({m, q, r});
                touched[size_t(f)] = 1;
                touched.push_back(1);
            }
        }
    }
    return true;
}

// Card 39W2: how uneven the triangles are. `thin`: the share of the area in triangles whose smallest angle is under 15
// degrees (a CAD mesh's fans: 0.5-0.6 of it; an SDF or subdivided organic mesh: under 0.03); `spread`: the edge lengths'
// standard deviation over their mean (a CAD mesh: 1-2; organic meshes: 0.1-0.7). Uneven: thin over 0.1 or spread over 1.
// DNURBS_QUADREMESH_EVEN=1 / 0 makes it always / never (for comparing).
struct Evenness {
    double thin = 0, spread = 0;
    bool uneven() const
    {
        if (const char* e = std::getenv("DNURBS_QUADREMESH_EVEN"); e && (*e == '0' || *e == '1')) return *e == '1';
        return thin > 0.1 || spread > 1.0;
    }
};
Evenness evennessOf(const TriMesh& T)
{
    Evenness ev;
    const double sin15 = std::sin(15 * ON_PI / 180);
    double area = 0, thinArea = 0, sum = 0, sum2 = 0;
    size_t n = 0;
    for (const auto& f : T.F) {
        const P3 &a = T.V[size_t(f[0])], &b = T.V[size_t(f[1])], &c = T.V[size_t(f[2])];
        const double ab = a.DistanceTo(b), bc = b.DistanceTo(c), ca = c.DistanceTo(a);
        const double twice = cross(b - a, c - a).Length();
        // The smallest angle is opposite the shortest edge: sin = 2 area / (the two other edges).
        const double lo = std::min({ab, bc, ca}), hi1 = std::max({ab, bc, ca}), mid = ab + bc + ca - lo - hi1;
        area += twice;
        if (hi1 * mid > 0 && twice / (hi1 * mid) < sin15) thinArea += twice;
        for (double l : {ab, bc, ca}) sum += l, sum2 += l * l, ++n;
    }
    if (area > 0) ev.thin = thinArea / area;
    if (n > 0 && sum > 0) {
        const double mean = sum / double(n);
        ev.spread = std::sqrt(std::max(0.0, sum2 / double(n) - mean * mean)) / mean;
    }
    return ev;
}

// The mesh cut by the plane coordinate[axis] = 0, the side >= 0 kept. Points on the plane get exactly 0 there.
TriMesh clipHalf(const TriMesh& T, int axis, double eps)
{
    TriMesh out;
    out.V = T.V;
    for (auto& p : out.V)
        if (std::abs(p[axis]) <= eps) p[axis] = 0;
    std::unordered_map<std::uint64_t, int> cut;
    auto cutPoint = [&](int a, int b) {
        auto it = cut.find(key(a, b));
        if (it != cut.end()) return it->second;
        const P3 &pa = out.V[size_t(a)], &pb = out.V[size_t(b)];
        const double t = pa[axis] / (pa[axis] - pb[axis]);
        P3 p = pa + t * (pb - pa);
        p[axis] = 0;
        out.V.push_back(p);
        cut[key(a, b)] = int(out.V.size()) - 1;
        return int(out.V.size()) - 1;
    };
    for (const auto& f : T.F) {
        std::vector<int> poly;
        for (int k = 0; k < 3; ++k) {
            const int a = f[size_t(k)], b = f[size_t((k + 1) % 3)];
            const double da = out.V[size_t(a)][axis], db = out.V[size_t(b)][axis];
            if (da >= 0) poly.push_back(a);
            if ((da > 0 && db < 0) || (da < 0 && db > 0)) poly.push_back(cutPoint(a, b));
        }
        if (poly.size() < 3) continue;
        bool allOn = true;
        for (int v : poly) allOn = allOn && out.V[size_t(v)][axis] == 0;
        if (allOn) continue;
        for (size_t i = 1; i + 1 < poly.size(); ++i) out.F.push_back({poly[0], poly[i], poly[i + 1]});
    }
    // Points no face uses dropped.
    std::vector<int> map(out.V.size(), -1);
    TriMesh c;
    for (auto& f : out.F) {
        for (int& v : f) {
            if (map[size_t(v)] < 0) {
                map[size_t(v)] = int(c.V.size());
                c.V.push_back(out.V[size_t(v)]);
            }
            v = map[size_t(v)];
        }
        c.F.push_back(f);
    }
    return c;
}

// ---------------------------------------------------------------- a grid of triangles and segments for nearest points

// closestOnTriangle: core/PointsFromObjects.h (through core/VoxelField.h).

P3 closestOnSegment(const P3& p, const P3& a, const P3& b)
{
    const V3 d = b - a;
    const double l2 = dot(d, d);
    if (l2 <= 0) return a;
    return a + d * std::clamp(dot(p - a, d) / l2, 0.0, 1.0);
}

struct Grid {
    double cell = 1;
    std::unordered_map<std::uint64_t, std::vector<int>> cells;
    static std::uint64_t ck(long x, long y, long z)
    {
        return (std::uint64_t(x & 0x1fffff) << 42) | (std::uint64_t(y & 0x1fffff) << 21) | std::uint64_t(z & 0x1fffff);
    }
    long c(double v) const { return long(std::floor(v / cell)); }
    void insert(int id, const ON_BoundingBox& b)
    {
        // Card 39T3 fix: a box that is not finite, or spans more than a million cells, is not put in (a point flung far
        // off once made this loop allocate gigabytes); nothing looked up near real points is lost by that.
        if (!(std::isfinite(b.m_min.x) && std::isfinite(b.m_min.y) && std::isfinite(b.m_min.z) && std::isfinite(b.m_max.x) &&
              std::isfinite(b.m_max.y) && std::isfinite(b.m_max.z)) ||
            !(cell > 0) || !std::isfinite(cell))
            return;
        const double span = (std::floor(b.m_max.x / cell) - std::floor(b.m_min.x / cell) + 1) *
                            (std::floor(b.m_max.y / cell) - std::floor(b.m_min.y / cell) + 1) *
                            (std::floor(b.m_max.z / cell) - std::floor(b.m_min.z / cell) + 1);
        if (!(span <= 1e6)) return;
        for (long x = c(b.m_min.x); x <= c(b.m_max.x); ++x)
            for (long y = c(b.m_min.y); y <= c(b.m_max.y); ++y)
                for (long z = c(b.m_min.z); z <= c(b.m_max.z); ++z) cells[ck(x, y, z)].push_back(id);
    }
    // Ids in the cells within `ring` cells of p.
    void near(const P3& p, int ring, std::vector<int>& out) const
    {
        out.clear();
        const long x0 = c(p.x), y0 = c(p.y), z0 = c(p.z);
        for (long x = x0 - ring; x <= x0 + ring; ++x)
            for (long y = y0 - ring; y <= y0 + ring; ++y)
                for (long z = z0 - ring; z <= z0 + ring; ++z) {
                    auto it = cells.find(ck(x, y, z));
                    if (it != cells.end()) out.insert(out.end(), it->second.begin(), it->second.end());
                }
    }
};

struct Surface {
    const TriMesh* T = nullptr;
    Grid grid;
    std::vector<std::array<P3, 2>> segs;  // feature segments
    std::vector<int> segLine;             // their line
    Grid segGrid;

    void build(const TriMesh& tm, double cell)
    {
        T = &tm;
        grid.cell = cell;
        for (size_t f = 0; f < tm.F.size(); ++f) {
            ON_BoundingBox b;
            for (int v : tm.F[f]) b.Set(tm.V[size_t(v)], b.IsValid());
            grid.insert(int(f), b);
        }
        segGrid.cell = cell;
    }
    void addSegment(const P3& a, const P3& b, int line)
    {
        ON_BoundingBox bb;
        bb.Set(a, false);
        bb.Set(b, true);
        segGrid.insert(int(segs.size()), bb);
        segs.push_back({a, b});
        segLine.push_back(line);
    }
    P3 onSurface(const P3& p, V3* normal = nullptr) const
    {
        std::vector<int> ids;
        for (int ring = 1; ring <= 4; ring *= 2) {
            grid.near(p, ring, ids);
            if (!ids.empty()) break;
        }
        P3 best = p;
        double bd = 1e300;
        int bf = -1;
        auto test = [&](int f) {
            const auto& F = T->F[size_t(f)];
            const P3 q = closestOnTriangle(p, T->V[size_t(F[0])], T->V[size_t(F[1])], T->V[size_t(F[2])]);
            const double d = p.DistanceToSquared(q);
            if (d < bd) bd = d, best = q, bf = f;
        };
        if (ids.empty())
            for (size_t f = 0; f < T->F.size(); ++f) test(int(f));
        else
            for (int f : ids) test(f);
        if (normal) {
            *normal = V3(0, 0, 0);
            if (bf >= 0) {
                const auto& F = T->F[size_t(bf)];
                *normal = unit(cross(T->V[size_t(F[1])] - T->V[size_t(F[0])], T->V[size_t(F[2])] - T->V[size_t(F[0])]));
            }
        }
        return best;
    }
    P3 onLine(const P3& p, int line) const
    {
        std::vector<int> ids;
        P3 best = ON_3dPoint::UnsetPoint;
        double bd = 1e300;
        for (int ring = 1; ring <= 8 && !best.IsValid(); ring *= 2) {
            segGrid.near(p, ring, ids);
            for (int s : ids) {
                if (segLine[size_t(s)] != line) continue;
                const P3 q = closestOnSegment(p, segs[size_t(s)][0], segs[size_t(s)][1]);
                const double d = p.DistanceToSquared(q);
                if (d < bd) bd = d, best = q;
            }
        }
        if (!best.IsValid())
            for (size_t s = 0; s < segs.size(); ++s) {
                if (segLine[s] != line) continue;
                const P3 q = closestOnSegment(p, segs[s][0], segs[s][1]);
                const double d = p.DistanceToSquared(q);
                if (d < bd) bd = d, best = q;
            }
        return best.IsValid() ? best : p;
    }
};

// ---------------------------------------------------------------- the levels of the smoothing

struct Level {
    std::vector<P3> v;
    std::vector<V3> n;
    std::vector<double> area, scale;
    std::vector<std::vector<int>> adj;
    std::vector<V3> cdir;        // a direction the cross must take (zero vector: free)
    std::vector<V3> curv;        // principal curvature direction
    std::vector<double> curvW;   // how strongly the cross is pulled to it
    std::vector<int> parent;     // the point of the next coarser level this one went into
    std::vector<V3> q;           // the cross (one of its four arms)
    std::vector<P3> o;           // the grid corner nearest the point
};

Level coarser(const Level& f)
{
    const size_t n = f.v.size();
    std::vector<std::tuple<double, int, int>> edges;
    for (size_t i = 0; i < n; ++i)
        for (int j : f.adj[i])
            if (int(i) < j) {
                const double a = f.area[i], b = f.area[size_t(j)];
                const double score = dot(f.n[i], f.n[size_t(j)]) * std::min(a, b) / std::max(std::max(a, b), 1e-300);
                edges.emplace_back(score, int(i), j);
            }
    std::sort(edges.begin(), edges.end(), [](auto& x, auto& y) { return std::get<0>(x) > std::get<0>(y); });
    Level c;
    std::vector<int> parent(n, -1);
    std::vector<std::vector<int>> members;
    for (const auto& [score, i, j] : edges) {
        if (parent[size_t(i)] >= 0 || parent[size_t(j)] >= 0) continue;
        parent[size_t(i)] = parent[size_t(j)] = int(members.size());
        members.push_back({i, j});
    }
    // A point left over joins the group of its best-matching neighbour (so each level has about half the points).
    for (size_t i = 0; i < n; ++i) {
        if (parent[i] >= 0) continue;
        int best = -1;
        double bestScore = -1e300;
        for (int j : f.adj[i]) {
            if (parent[size_t(j)] < 0) continue;
            const double score = dot(f.n[i], f.n[size_t(j)]);
            if (score > bestScore) bestScore = score, best = j;
        }
        if (best >= 0 && bestScore > 0) {
            parent[i] = parent[size_t(best)];
            members[size_t(parent[i])].push_back(int(i));
        } else {
            parent[i] = int(members.size());
            members.push_back({int(i)});
        }
    }
    const size_t m = members.size();
    c.v.resize(m);
    c.n.resize(m);
    c.area.resize(m);
    c.scale.resize(m);
    c.cdir.assign(m, V3(0, 0, 0));
    c.curv.resize(m);
    c.curvW.resize(m);
    c.adj.resize(m);
    for (size_t k = 0; k < m; ++k) {
        double a = 0, sc = 0;
        V3 p(0, 0, 0), nn(0, 0, 0);
        int strongest = members[k][0];
        for (int i : members[k]) {
            const double w = std::max(f.area[size_t(i)], 1e-300);
            a += w;
            p += vec(f.v[size_t(i)]) * w;
            nn += f.n[size_t(i)] * w;
            sc += f.scale[size_t(i)] * w;
            if (f.curvW[size_t(i)] > f.curvW[size_t(strongest)]) strongest = i;
            if (f.cdir[size_t(i)].Length() > 0 && c.cdir[k].Length() == 0) c.cdir[k] = f.cdir[size_t(i)];
        }
        c.area[k] = a;
        c.v[k] = P3(p / a);
        c.n[k] = unit(nn);
        if (c.n[k].Length() == 0) c.n[k] = f.n[size_t(members[k][0])];
        c.scale[k] = sc / a;
        c.curv[k] = f.curv[size_t(strongest)];
        c.curvW[k] = f.curvW[size_t(strongest)];
    }
    for (size_t i = 0; i < n; ++i)
        for (int j : f.adj[i])
            if (parent[i] != parent[size_t(j)]) c.adj[size_t(parent[i])].push_back(parent[size_t(j)]);
    for (auto& a : c.adj) {
        std::sort(a.begin(), a.end());
        a.erase(std::unique(a.begin(), a.end()), a.end());
    }
    const_cast<Level&>(f).parent = parent;
    return c;
}

// Of the four arms of the cross (q0 about n0) and of (q1 about n1), the pair closest to each other.
inline std::pair<V3, V3> matchCross(const V3& q0, const V3& n0, const V3& q1, const V3& n1)
{
    const V3 A[2] = {q0, cross(n0, q0)};
    const V3 B[2] = {q1, cross(n1, q1)};
    double best = -1;
    int ba = 0, bb = 0;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            const double s = std::abs(dot(A[i], B[j]));
            if (s > best) best = s, ba = i, bb = j;
        }
    return {A[ba], dot(A[ba], B[bb]) < 0 ? -B[bb] : B[bb]};
}

// `go`: asked after every sweep (false: stop here). Twenty-four sweeps of the finest level of a large mesh take seconds:
// asked only once a level, a Cancel given then was not taken up for 5.5 s (20 000 quads of a 32 000-face mesh).
bool smoothCross(Level& L, int sweeps, const std::vector<int>& order, const std::function<bool()>& go = {})
{
    for (int s = 0; s < sweeps; ++s) {
        if (s > 0 && go && !go()) return false;
        for (int i : order) {
            const V3& n = L.n[size_t(i)];
            if (L.cdir[size_t(i)].Length() > 0) {
                L.q[size_t(i)] = across(L.cdir[size_t(i)], n);
                continue;
            }
            V3 sum = L.q[size_t(i)];
            double w = 0;
            auto take = [&](const V3& qj, const V3& nj, double wj) {
                const auto [a, b] = matchCross(sum, n, qj, nj);
                sum = a * w + b * wj;
                w += wj;
                sum = unit(sum - n * dot(n, sum));
                if (sum.Length() == 0) sum = a;
            };
            for (int j : L.adj[size_t(i)]) take(L.q[size_t(j)], L.n[size_t(j)], 1.0);
            if (L.curvW[size_t(i)] > 0) take(across(L.curv[size_t(i)], n), n, L.curvW[size_t(i)]);
            if (w > 0) L.q[size_t(i)] = sum;
        }
    }
    return true;
}

inline P3 middlePoint(const P3& p0, const V3& n0, const P3& p1, const V3& n1)
{
    const double n0p0 = dot(n0, vec(p0)), n0p1 = dot(n0, vec(p1)), n1p0 = dot(n1, vec(p0)), n1p1 = dot(n1, vec(p1));
    const double n0n1 = dot(n0, n1);
    const double denom = 1.0 / (1.0 - n0n1 * n0n1 + 1e-4);
    const double l0 = 2 * (n0p1 - n0p0 - n0n1 * (n1p0 - n1p1)) * denom;
    const double l1 = 2 * (n1p0 - n1p1 - n0n1 * (n0p1 - n0p0)) * denom;
    return 0.5 * (p0 + p1) - 0.25 * (n0 * l0 + n1 * l1);
}

inline P3 gridFloor(const P3& o, const V3& q, const V3& t, const P3& p, double s)
{
    const V3 d = p - o;
    return o + q * (std::floor(dot(q, d) / s) * s) + t * (std::floor(dot(t, d) / s) * s);
}
inline P3 gridRound(const P3& o, const V3& q, const V3& t, const P3& p, double s)
{
    const V3 d = p - o;
    return o + q * (std::round(dot(q, d) / s) * s) + t * (std::round(dot(t, d) / s) * s);
}

// Of the grid corners of point 0 (corner o0, cross q0, at p0) and of point 1 near the middle of their tangent planes,
// the closest pair.
inline std::pair<P3, P3> matchGrid(const P3& p0, const V3& n0, const V3& q0, const P3& o0, const P3& p1, const V3& n1,
                                   const V3& q1, const P3& o1, double s)
{
    const V3 t0 = cross(n0, q0), t1 = cross(n1, q1);
    const P3 mid = middlePoint(p0, n0, p1, n1);
    const P3 a0 = gridFloor(o0, q0, t0, mid, s), a1 = gridFloor(o1, q1, t1, mid, s);
    double best = 1e300;
    P3 r0 = a0, r1 = a1;
    for (int i = 0; i < 4; ++i) {
        const P3 c0 = a0 + (q0 * double(i & 1) + t0 * double((i & 2) >> 1)) * s;
        for (int j = 0; j < 4; ++j) {
            const P3 c1 = a1 + (q1 * double(j & 1) + t1 * double((j & 2) >> 1)) * s;
            const double d = c0.DistanceToSquared(c1);
            if (d < best) best = d, r0 = c0, r1 = c1;
        }
    }
    return {r0, r1};
}

// (`go`: as smoothCross's.)
bool smoothGrid(Level& L, int sweeps, const std::vector<int>& order, const std::vector<char>* corner,
                const std::vector<V3>* lineDir, const std::function<bool()>& go = {})
{
    for (int s = 0; s < sweeps; ++s) {
        if (s > 0 && go && !go()) return false;
        for (int i : order) {
            const size_t I = size_t(i);
            const P3& v = L.v[I];
            const V3& n = L.n[I];
            const V3& q = L.q[I];
            if (corner && (*corner)[I]) {
                L.o[I] = v;
                continue;
            }
            P3 sum = L.o[I];
            double w = 0;
            for (int j : L.adj[I]) {
                const size_t J = size_t(j);
                const double sc = 0.5 * (L.scale[I] + L.scale[J]);
                const auto [a, b] = matchGrid(v, n, q, sum, L.v[J], L.n[J], L.q[J], L.o[J], sc);
                sum = P3((vec(a) * w + vec(b)) / (w + 1));
                w += 1;
                sum = sum - n * dot(n, sum - v);
            }
            if (w == 0) continue;
            P3 o = gridRound(sum, q, cross(n, q), v, L.scale[I]);
            if (lineDir && (*lineDir)[I].Length() > 0) {
                const V3& d = (*lineDir)[I];
                o = v + d * dot(d, o - v);
            }
            L.o[I] = o;
        }
    }
    return true;
}

struct UnionFind {
    std::vector<int> p;
    explicit UnionFind(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
    int find(int x)
    {
        while (p[size_t(x)] != x) x = p[size_t(x)] = p[size_t(p[size_t(x)])];
        return x;
    }
    void join(int a, int b)
    {
        a = find(a), b = find(b);
        if (a != b) p[size_t(std::max(a, b))] = std::min(a, b);
    }
};

// Polygons of more than four sides cut into quads (and one triangle when odd), the cuts as short as can be.
void splitInto(const std::vector<int>& loop, const std::vector<P3>& pts, std::vector<std::vector<int>>& out)
{
    const size_t n = loop.size();
    if (n <= 4) {
        out.push_back(loop);
        return;
    }
    size_t bestStart = 0;
    double best = 1e300;
    for (size_t s = 0; s < n; ++s) {
        double len = 0;
        for (size_t k = 3; k + 1 < n; k += 2) len += pts[size_t(loop[s])].DistanceTo(pts[size_t(loop[(s + k) % n])]);
        if (len < best) best = len, bestStart = s;
    }
    std::vector<int> r(n);
    for (size_t i = 0; i < n; ++i) r[i] = loop[(bestStart + i) % n];
    size_t k = 1;
    while (n - k + 1 > 4) {
        out.push_back({r[0], r[k], r[k + 1], r[k + 2]});
        k += 2;
    }
    if (n - k + 1 == 4) out.push_back({r[0], r[k], r[k + 1], r[k + 2]});
    else out.push_back({r[0], r[k], r[k + 1]});
}

// Pairs of triangles sharing an edge made one quad where the quad comes out convex and near square (corners within
// 50 degrees of right angles), the squarest first.
void mergeTriangles(std::vector<std::vector<int>>& faces, const std::vector<P3>& pts)
{
    std::unordered_map<std::uint64_t, std::vector<int>> byEdge;
    for (size_t f = 0; f < faces.size(); ++f)
        if (faces[f].size() == 3)
            for (int k = 0; k < 3; ++k) byEdge[key(faces[f][size_t(k)], faces[f][size_t((k + 1) % 3)])].push_back(int(f));
    struct Cand {
        double score;
        int f, g;
        std::vector<int> quad;
    };
    std::vector<Cand> cands;
    for (const auto& [k, fs] : byEdge) {
        if (fs.size() != 2) continue;
        const auto& A = faces[size_t(fs[0])];
        const auto& B = faces[size_t(fs[1])];
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        int oa = -1, ob = -1;
        for (int v : A)
            if (v != a && v != b) oa = v;
        for (int v : B)
            if (v != a && v != b) ob = v;
        if (oa < 0 || ob < 0 || oa == ob) continue;
        // The quad: A's loop with B's third corner put in across the shared edge.
        std::vector<int> quad;
        for (size_t i = 0; i < 3; ++i) {
            quad.push_back(A[i]);
            const int x = A[i], y = A[(i + 1) % 3];
            if ((x == a && y == b) || (x == b && y == a)) quad.push_back(ob);
        }
        if (quad.size() != 4) continue;
        V3 nsum(0, 0, 0);
        for (int i = 0; i < 4; ++i)
            nsum += cross(pts[size_t(quad[size_t((i + 1) % 4)])] - pts[size_t(quad[size_t(i)])],
                          pts[size_t(quad[size_t((i + 3) % 4)])] - pts[size_t(quad[size_t(i)])]);
        const V3 n = unit(nsum);
        double worst = 0;
        bool convex = true;
        for (int i = 0; i < 4; ++i) {
            const P3& p = pts[size_t(quad[size_t(i)])];
            const V3 e1 = unit(pts[size_t(quad[size_t((i + 1) % 4)])] - p), e0 = unit(pts[size_t(quad[size_t((i + 3) % 4)])] - p);
            convex = convex && dot(cross(e1, e0), n) > 0;
            worst = std::max(worst, std::abs(std::acos(std::clamp(dot(e0, e1), -1.0, 1.0)) * 180 / ON_PI - 90));
        }
        if (convex && worst < 50) cands.push_back({worst, fs[0], fs[1], quad});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& x, const Cand& y) { return x.score < y.score; });
    std::vector<char> gone(faces.size(), 0);
    for (auto& c : cands) {
        if (gone[size_t(c.f)] || gone[size_t(c.g)]) continue;
        gone[size_t(c.f)] = gone[size_t(c.g)] = 1;
        faces.push_back(std::move(c.quad));
        gone.push_back(0);
    }
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < faces.size(); ++f)
        if (!gone[f]) kept.push_back(std::move(faces[f]));
    faces.swap(kept);
}

// Faces kept so the result is a manifold: a face that would run along an edge the same way as a face kept already (or
// give an edge a third face) is dropped, quads kept first; a point where faces meet only at the point (two fans) gets
// a copy for each fan after the first.
void makeManifold(std::vector<std::vector<int>>& faces, std::vector<P3>& pts, std::vector<char>& onOpen, std::vector<int>& source)
{
    auto dk = [](int a, int b) { return (std::uint64_t(unsigned(a)) << 32) | unsigned(b); };
    std::vector<size_t> order(faces.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return (faces[a].size() == 4) > (faces[b].size() == 4); });
    std::unordered_set<std::uint64_t> used;
    std::vector<std::vector<int>> kept;
    for (size_t f : order) {
        const auto& F = faces[f];
        bool ok = true;
        for (size_t a = 0; a < F.size() && ok; ++a) {
            const int x = F[a], y = F[(a + 1) % F.size()];
            ok = x != y && !used.count(dk(x, y));
        }
        if (!ok) continue;
        for (size_t a = 0; a < F.size(); ++a) used.insert(dk(F[a], F[(a + 1) % F.size()]));
        kept.push_back(F);
    }
    faces.swap(kept);
    // Fans round each point.
    std::vector<std::vector<int>> at(pts.size());
    for (size_t f = 0; f < faces.size(); ++f)
        for (int v : faces[f]) at[size_t(v)].push_back(int(f));
    for (size_t v = 0; v < at.size(); ++v) {
        const auto& fs = at[v];
        if (fs.size() < 2) continue;
        // Faces round v joined across the edges from v.
        std::unordered_map<int, std::vector<int>> byOther;
        for (int f : fs) {
            const auto& F = faces[size_t(f)];
            for (size_t a = 0; a < F.size(); ++a)
                if (F[a] == int(v)) {
                    byOther[F[(a + 1) % F.size()]].push_back(f);
                    byOther[F[(a + F.size() - 1) % F.size()]].push_back(f);
                }
        }
        std::unordered_map<int, int> fan;
        int fans = 0;
        for (int f0 : fs) {
            if (fan.count(f0)) continue;
            std::vector<int> stack{f0};
            fan[f0] = fans;
            while (!stack.empty()) {
                const int f = stack.back();
                stack.pop_back();
                const auto& F = faces[size_t(f)];
                for (size_t a = 0; a < F.size(); ++a) {
                    if (F[a] != int(v)) continue;
                    for (int o : {F[(a + 1) % F.size()], F[(a + F.size() - 1) % F.size()]})
                        for (int g : byOther[o])
                            if (!fan.count(g)) {
                                fan[g] = fans;
                                stack.push_back(g);
                            }
                }
            }
            ++fans;
        }
        if (fans < 2) continue;
        std::vector<int> copyOf(static_cast<size_t>(fans), static_cast<int>(v));
        for (int k = 1; k < fans; ++k) {
            copyOf[size_t(k)] = int(pts.size());
            pts.push_back(pts[v]);
            onOpen.push_back(onOpen[v]);
            source.push_back(source[v]);
        }
        for (int f : fs)
            for (int& x : faces[size_t(f)])
                if (x == int(v)) x = copyOf[size_t(fan[f])];
    }
}

// Holes left where the grid did not close up (loops of edges with a face on one side only) filled with quads (and a
// triangle when odd). Loops most of whose points lie on the input's own open edges (`onOpen`) are real holes and stay.
void fillGaps(std::vector<std::vector<int>>& faces, std::vector<P3>& pts, std::vector<char>& onOpen, std::vector<int>& source)
{
    std::unordered_map<std::uint64_t, int> half;  // directed edge -> count
    auto dk = [](int a, int b) { return (std::uint64_t(unsigned(a)) << 32) | unsigned(b); };
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) ++half[dk(f[a], f[(a + 1) % f.size()])];
    // Boundary half-edges, turned round (the hole's own direction).
    std::unordered_map<int, std::vector<int>> next;
    for (const auto& [k, n] : half) {
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        if (!half.count(dk(b, a))) next[b].push_back(a);
    }
    std::set<std::uint64_t> done;
    for (auto& [start, outs] : next)
        for (int first : outs) {
            if (done.count(dk(start, first))) continue;
            std::vector<int> loop{start};
            int u = start, v = first;
            bool ok = false;
            for (int len = 0; len < 64; ++len) {
                done.insert(dk(u, v));
                if (v == start) {
                    ok = true;
                    break;
                }
                auto it = next.find(v);
                if (it == next.end()) break;
                // Where two holes touch at a point, the way on that turns back most sharply stays in this hole.
                int w = -1;
                double best = -2;
                for (int c : it->second) {
                    if (done.count(dk(v, c))) continue;
                    const double cosA = dot(unit(pts[size_t(u)] - pts[size_t(v)]), unit(pts[size_t(c)] - pts[size_t(v)]));
                    if (cosA > best) best = cosA, w = c;
                }
                if (w < 0) break;
                loop.push_back(v);
                u = v;
                v = w;
            }
            if (!ok || loop.size() < 3) continue;
            size_t onEdge = 0;
            for (int c : loop) onEdge += onOpen[size_t(c)] ? 1 : 0;
            std::vector<std::vector<int>> simple;
            if (4 * onEdge >= 3 * loop.size()) {
                // A real hole (or the outline): only its notches are filled, each a run of points off the open edge
                // between two on it, closed along the edge.
                const size_t n = loop.size();
                size_t s0 = 0;
                while (s0 < n && !(onOpen[size_t(loop[s0])] && !onOpen[size_t(loop[(s0 + 1) % n])])) ++s0;
                for (size_t k = 0; s0 < n && k < n;) {
                    const size_t a = (s0 + k) % n;
                    if (!onOpen[size_t(loop[a])] || onOpen[size_t(loop[(a + 1) % n])]) {
                        ++k;
                        continue;
                    }
                    std::vector<int> notch{loop[a]};
                    size_t m = k + 1;
                    while (m < k + n && !onOpen[size_t(loop[(s0 + m) % n])]) notch.push_back(loop[(s0 + m) % n]), ++m;
                    if (m >= k + n) break;
                    notch.push_back(loop[(s0 + m) % n]);
                    if (notch.size() >= 3) simple.push_back(notch);
                    k = m;
                }
            } else {
                simple.push_back({});
            }
            // A loop through a point twice is cut there into simple loops.
            if (simple.size() == 1 && simple[0].empty()) {
                simple.clear();
                std::vector<int> stack;
                std::unordered_map<int, size_t> at;
                for (int c : loop) {
                    auto it = at.find(c);
                    if (it != at.end()) {
                        simple.emplace_back(stack.begin() + std::ptrdiff_t(it->second), stack.end());
                        for (size_t k = it->second + 1; k < stack.size(); ++k) at.erase(stack[k]);
                        stack.resize(it->second + 1);
                        continue;
                    }
                    at[c] = stack.size();
                    stack.push_back(c);
                }
                simple.push_back(stack);
            }
            for (const auto& sl : simple) {
                if (sl.size() < 3) continue;
                std::vector<std::vector<int>> made;
                if (sl.size() <= 6) splitInto(sl, pts, made);
                // Not where a cut across the hole is an edge the mesh has already (it would take a third face).
                bool clash = false;
                for (const auto& f : made)
                    for (size_t a = 0; a < f.size(); ++a) {
                        const int x = f[a], y = f[(a + 1) % f.size()];
                        if (half.count(dk(x, y))) clash = true;
                    }
                if (clash || made.empty()) {
                    // A point in the middle, quads (and a triangle when odd) round it.
                    made.clear();
                    V3 c(0, 0, 0);
                    for (int v : sl) c += vec(pts[size_t(v)]);
                    const int mid = int(pts.size());
                    pts.push_back(P3(c / double(sl.size())));
                    onOpen.push_back(0);
                    source.push_back(-1);
                    const size_t n = sl.size();
                    size_t i = 0;
                    for (; i + 2 <= n; i += 2) made.push_back({mid, sl[i], sl[i + 1], sl[(i + 2) % n]});
                    if (i < n) made.push_back({mid, sl[i], sl[0]});
                }
                for (auto& f : made) {
                    for (size_t a = 0; a < f.size(); ++a) ++half[dk(f[a], f[(a + 1) % f.size()])];
                    faces.push_back(std::move(f));
                }
            }
        }
}

// ---------------------------------------------------------------- the user, 2026-11-17: a tidier net of quads

// Fewer poles in a net of quads, by three local changes, each kept only when it brings the points' edge counts nearer
// four (interior points; points in `fixed` never change their count, nor do they move to other faces):
//  - a point with two faces (a "doublet") taken out, its two faces made one;
//  - a quad whose opposite corners both have three edges folded along that diagonal (the two corners made one, four edges);
//  - an edge between two quads turned to join the other corners of the six-sided ring round them.
// `pts` may gain nothing; points no face uses any more stay (the caller numbers again).
int reducePoles(std::vector<P3>& pts, std::vector<std::vector<int>>& faces, const std::vector<char>& fixed)
{
    int changes = 0;
    auto newell = [&](const std::vector<int>& F) {
        V3 nw(0, 0, 0);
        for (size_t a = 0; a < F.size(); ++a) {
            const P3& p = pts[size_t(F[a])];
            const P3& r = pts[size_t(F[(a + 1) % F.size()])];
            nw += V3((p.y - r.y) * (p.z + r.z), (p.z - r.z) * (p.x + r.x), (p.x - r.x) * (p.y + r.y));
        }
        return nw;
    };
    auto sq = [](int v) { return double((v - 4) * (v - 4)); };
    for (int pass = 0; pass < 30; ++pass) {
        const size_t np = pts.size();
        std::vector<std::vector<int>> vf(np);
        std::unordered_map<std::uint64_t, int> half;  // directed edge a->b -> face
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& F = faces[f];
            for (size_t a = 0; a < F.size(); ++a) {
                vf[size_t(F[a])].push_back(int(f));
                half[(std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()])] = int(f);
            }
        }
        auto faceOf = [&](int a, int b) {
            auto it = half.find((std::uint64_t(unsigned(a)) << 32) | unsigned(b));
            return it == half.end() ? -1 : it->second;
        };
        // Interior: every edge at the point has its twin.
        std::vector<char> interior(np, 1);
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& F = faces[f];
            for (size_t a = 0; a < F.size(); ++a)
                if (faceOf(F[(a + 1) % F.size()], F[a]) < 0) interior[size_t(F[a])] = interior[size_t(F[(a + 1) % F.size()])] = 0;
        }
        std::vector<int> val(np, 0);
        for (size_t i = 0; i < np; ++i) val[i] = int(vf[i].size());
        auto free = [&](int v) { return interior[size_t(v)] && !fixed[size_t(v)]; };
        auto neighbours = [&](int v) {
            std::vector<int> out;
            for (int f : vf[size_t(v)]) {
                const auto& F = faces[size_t(f)];
                for (size_t a = 0; a < F.size(); ++a)
                    if (F[a] == v) out.push_back(F[(a + 1) % F.size()]), out.push_back(F[(a + F.size() - 1) % F.size()]);
            }
            std::sort(out.begin(), out.end());
            out.erase(std::unique(out.begin(), out.end()), out.end());
            return out;
        };
        std::vector<char> lockV(np, 0), deadF(faces.size(), 0);
        std::vector<int> mergeInto(np, -1);
        int done = 0;
        auto lockFree = [&](std::initializer_list<int> vs) {
            for (int v : vs)
                if (lockV[size_t(v)]) return false;
            return true;
        };
        auto lock = [&](std::initializer_list<int> vs) {
            for (int v : vs) lockV[size_t(v)] = 1;
        };
        // Doublets: two quads joined along both edges at a point (the point's only faces, or a pinch where its fan
        // closes early) made one.
        for (size_t f1i = 0; f1i < faces.size(); ++f1i) {
            if (deadF[f1i] || faces[f1i].size() != 4) continue;
            int f2 = -1;
            size_t v = 0;
            for (size_t a = 0; a < 4 && f2 < 0; ++a) {
                const auto& F = faces[f1i];
                const int x = F[a], next = F[(a + 1) % 4], prev = F[(a + 3) % 4];
                const int g1 = faceOf(next, x), g2 = faceOf(x, prev);
                if (g1 >= 0 && g1 == g2 && size_t(g1) != f1i) f2 = g1, v = size_t(x);
            }
            if (f2 < 0 || lockV[v] || fixed[v]) continue;  // a point of a line or a corner stays (the line would be cut)
            const int f1 = int(f1i);
            if (deadF[size_t(f2)] || faces[size_t(f2)].size() != 4) continue;
            auto rot = [&](int f) {
                std::vector<int> F = faces[size_t(f)];
                std::rotate(F.begin(), std::find(F.begin(), F.end(), int(v)), F.end());
                return F;
            };
            const auto A = rot(f1), B = rot(f2);
            if (A[1] != B[3] || A[3] != B[1]) continue;
            if (!lockFree({A[1], A[2], A[3], B[2]})) continue;
            if (A[2] == B[2] || A[1] == A[3] || B[2] == A[1] || B[2] == A[3]) continue;
            faces[size_t(f1)] = {A[1], A[2], A[3], B[2]};
            deadF[size_t(f2)] = 1;
            lock({int(v), A[1], A[2], A[3], B[2]});
            ++done;
        }
        // Quads with two three-edge corners across.
        for (size_t f = 0; f < faces.size(); ++f) {
            if (deadF[f] || faces[f].size() != 4) continue;
            const auto F = faces[f];
            for (int k = 0; k < 2; ++k) {
                const int a = F[size_t(k)], b = F[size_t(k + 1)], c = F[size_t(k + 2)], d = F[size_t((k + 3) % 4)];
                if (!free(a) || !free(c) || !free(b) || !free(d)) continue;
                if (!lockFree({a, b, c, d})) continue;
                const int va = val[size_t(a)], vc = val[size_t(c)], vb = val[size_t(b)], vd = val[size_t(d)];
                if (vb - 1 < 3 || vd - 1 < 3) continue;
                const double before = sq(va) + sq(vc) + sq(vb) + sq(vd);
                const double after = sq(va + vc - 2) + sq(vb - 1) + sq(vd - 1);
                if (after >= before) continue;
                // a and c share no neighbour but b and d.
                const auto na = neighbours(a), nc = neighbours(c);
                std::vector<int> common;
                std::set_intersection(na.begin(), na.end(), nc.begin(), nc.end(), std::back_inserter(common));
                if (common.size() != 2) continue;
                bool touched = false;
                for (int g : vf[size_t(c)]) {
                    touched = touched || deadF[size_t(g)];
                    // No other face of c may hold a too (it would get a twice).
                    if (size_t(g) != f) touched = touched || std::find(faces[size_t(g)].begin(), faces[size_t(g)].end(), a) != faces[size_t(g)].end();
                }
                for (int g : vf[size_t(a)]) touched = touched || deadF[size_t(g)];
                if (touched) continue;
                pts[size_t(a)] = 0.5 * (pts[size_t(a)] + pts[size_t(c)]);
                for (int g : vf[size_t(c)])
                    for (int& x : faces[size_t(g)])
                        if (x == c) x = a;
                deadF[f] = 1;
                lock({a, b, c, d});
                for (int x : na) lockV[size_t(x)] = 1;
                for (int x : nc) lockV[size_t(x)] = 1;
                ++done;
                break;
            }
        }
        // Edges turned.
        for (size_t f = 0; f < faces.size(); ++f) {
            if (deadF[f] || faces[f].size() != 4) continue;
            for (int k = 0; k < 4; ++k) {
                const auto& F0 = faces[f];
                if (F0.size() != 4) break;
                const int a = F0[size_t(k)], b = F0[size_t((k + 1) % 4)];
                if (a > b) continue;  // each edge once
                const int g = faceOf(b, a);
                if (g < 0 || size_t(g) == f || deadF[size_t(g)] || faces[size_t(g)].size() != 4) continue;
                if (!free(a) || !free(b)) continue;
                std::vector<int> A = F0, B = faces[size_t(g)];
                std::rotate(A.begin(), std::find(A.begin(), A.end(), a), A.end());  // a b c d
                std::rotate(B.begin(), std::find(B.begin(), B.end(), b), B.end());  // b a e f
                if (A[1] != b || B[1] != a) continue;
                const int H[6] = {b, A[2], A[3], a, B[2], B[3]};
                bool ok = true;
                {
                    std::vector<int> u(H, H + 6);
                    std::sort(u.begin(), u.end());
                    ok = std::adjacent_find(u.begin(), u.end()) == u.end();  // the two quads share this edge only
                }
                for (int x : H) ok = ok && !lockV[size_t(x)];
                if (!ok) continue;
                const int va = val[size_t(a)], vb = val[size_t(b)];
                if (va - 1 < 3 || vb - 1 < 3) continue;
                double bestGain = 0;
                int best = -1;
                for (int r = 1; r <= 2; ++r) {
                    const int p = H[r], q = H[r + 3];
                    if (!free(p) || !free(q) || p == q) continue;
                    const auto np2 = neighbours(p);
                    if (std::binary_search(np2.begin(), np2.end(), q)) continue;
                    const double before = sq(va) + sq(vb) + sq(val[size_t(p)]) + sq(val[size_t(q)]);
                    const double after = sq(va - 1) + sq(vb - 1) + sq(val[size_t(p)] + 1) + sq(val[size_t(q)] + 1);
                    if (before - after > bestGain) bestGain = before - after, best = r;
                }
                if (best < 0) continue;
                std::vector<int> Q1, Q2;
                for (int t = 0; t < 4; ++t) Q1.push_back(H[(best + t) % 6]), Q2.push_back(H[(best + 3 + t) % 6]);
                // The new quads turn the way the old ones did, and have area.
                const V3 nOld = unit(newell(A) + newell(B)), n1 = newell(Q1), n2 = newell(Q2);
                if (dot(unit(n1), nOld) < 0.5 || dot(unit(n2), nOld) < 0.5) continue;
                faces[f] = Q1;
                faces[size_t(g)] = Q2;
                for (int x : H) lockV[size_t(x)] = 1;
                ++done;
                break;
            }
        }
        if (done == 0) break;
        changes += done;
        std::vector<std::vector<int>> kept;
        for (size_t f = 0; f < faces.size(); ++f)
            if (!deadF[f]) kept.push_back(std::move(faces[f]));
        faces.swap(kept);
    }
    return changes;
}

// Triangles left among quads paired off: each walks across quads (a triangle and the quad beside it make five sides,
// cut again into a quad and a triangle one face further on) until it meets another, and the two make a quad. A closed
// net always has an even number of triangles; on an open net a triangle left over walks to an open edge, which gets a
// point in its middle (`addMiddle` makes it), making it a quad. No walk crosses an edge `feature` names (creases, open
// edges). Gives the triangles left.
int pairTriangles(std::vector<P3>& pts, std::vector<std::vector<int>>& faces, const std::function<bool(int, int)>& feature,
                  const std::function<int(int, int)>& addMiddle)
{
    auto hk = [](int a, int b) { return (std::uint64_t(unsigned(a)) << 32) | unsigned(b); };
    std::unordered_map<std::uint64_t, int> half;
    std::vector<char> dead(faces.size(), 0);
    auto unset = [&](int f) {
        const auto& F = faces[size_t(f)];
        for (size_t a = 0; a < F.size(); ++a) half.erase(hk(F[a], F[(a + 1) % F.size()]));
    };
    auto set = [&](int f, std::vector<int> F) {
        faces[size_t(f)] = std::move(F);
        const auto& G = faces[size_t(f)];
        for (size_t a = 0; a < G.size(); ++a) half[hk(G[a], G[(a + 1) % G.size()])] = f;
    };
    for (size_t f = 0; f < faces.size(); ++f) set(int(f), faces[f]);
    auto twin = [&](int a, int b) {
        auto it = half.find(hk(b, a));
        return it == half.end() ? -1 : it->second;
    };
    auto hasEdge = [&](int a, int b) { return half.count(hk(a, b)) || half.count(hk(b, a)); };
    // Faces f and g joined across their shared edge (f runs u->v): one loop.
    auto merged = [&](int f, int g, int u, int v) {
        std::vector<int> A = faces[size_t(f)], B = faces[size_t(g)];
        std::rotate(A.begin(), std::find(A.begin(), A.end(), v), A.end());  // v ... u
        std::rotate(B.begin(), std::find(B.begin(), B.end(), u), B.end());  // u ... v
        std::vector<int> P(A.begin(), A.end() - 1);
        P.insert(P.end(), B.begin(), B.end() - 1);
        return P;
    };
    auto sharedEdge = [&](int f, int g, int& u, int& v) {
        const auto& F = faces[size_t(f)];
        for (size_t a = 0; a < F.size(); ++a)
            if (twin(F[a], F[(a + 1) % F.size()]) == g) {
                u = F[a], v = F[(a + 1) % F.size()];
                return true;
            }
        return false;
    };
    // A triangle with the open edge a->b: a middle point there makes it a quad.
    auto openToQuad = [&](int f, int a, int b) {
        std::vector<int> T = faces[size_t(f)];
        std::rotate(T.begin(), std::find(T.begin(), T.end(), a), T.end());
        if (T.size() != 3 || T[1] != b) return false;
        const int m = addMiddle(a, b);
        unset(f);
        set(f, {a, m, b, T[2]});
        return true;
    };
    // Walks the triangle along `path` (faces after it, the last the goal); false when a step cannot be made.
    auto walk = [&](const std::vector<int>& path, bool toOpen) {
        int cur = path[0];
        if (path.size() == 1) {
            if (!toOpen) return false;
            const auto T = faces[size_t(cur)];
            for (size_t a = 0; a < 3; ++a)
                if (twin(T[a], T[(a + 1) % 3]) < 0) return openToQuad(cur, T[a], T[(a + 1) % 3]);
            return false;
        }
        for (size_t i = 1; i < path.size(); ++i) {
            const int nxt = path[i];
            const bool last = i + 1 == path.size();
            int u = -1, v = -1;
            if (!sharedEdge(cur, nxt, u, v)) return false;
            std::vector<int> P = merged(cur, nxt, u, v);
            {
                std::vector<int> s(P);
                std::sort(s.begin(), s.end());
                if (std::adjacent_find(s.begin(), s.end()) != s.end()) return false;
            }
            if (last && !toOpen) {
                if (P.size() != 4) return false;
                unset(cur), unset(nxt);
                set(nxt, P);
                faces[size_t(cur)].clear();
                dead[size_t(cur)] = 1;
                return true;
            }
            if (P.size() != 5) return false;
            // The edge the triangle must keep: towards the next face, or the open edge at the goal.
            int x = -1, y = -1;
            for (size_t a = 0; a < 5 && x < 0; ++a) {
                const int t = twin(P[a], P[(a + 1) % 5]);
                if (last ? t < 0 : t == path[i + 1]) x = int(a), y = int((a + 1) % 5);
            }
            if (x < 0) return false;
            // Two ways to cut: the new edge from the triangle's third corner after or before (x, y).
            std::vector<int> bestT, bestQ;
            double bestLen = 1e300;
            for (int way = 0; way < 2; ++way) {
                std::vector<int> T3, Q4;
                if (way == 0) {
                    T3 = {P[size_t(x)], P[size_t(y)], P[size_t((x + 2) % 5)]};
                    Q4 = {P[size_t((x + 2) % 5)], P[size_t((x + 3) % 5)], P[size_t((x + 4) % 5)], P[size_t(x)]};
                } else {
                    T3 = {P[size_t((x + 4) % 5)], P[size_t(x)], P[size_t(y)]};
                    Q4 = {P[size_t(y)], P[size_t((x + 2) % 5)], P[size_t((x + 3) % 5)], P[size_t((x + 4) % 5)]};
                }
                const int d0 = way == 0 ? T3[2] : T3[0], d1 = way == 0 ? T3[0] : T3[2];
                if (hasEdge(d0, d1)) continue;
                const double len = pts[size_t(d0)].DistanceTo(pts[size_t(d1)]);
                if (len < bestLen) bestLen = len, bestT = T3, bestQ = Q4;
            }
            if (bestT.empty()) return false;
            unset(cur), unset(nxt);
            set(cur, bestQ);
            set(nxt, bestT);
            cur = nxt;
            if (last) return openToQuad(nxt, P[size_t(x)], P[size_t(y)]);
        }
        return false;
    };
    std::set<int> stuck;
    for (int round = 0; round < 2; ++round) {
        const bool toOpen = round == 1;
        for (size_t guard = 0; guard < faces.size() + 8; ++guard) {
            int t0 = -1;
            for (size_t f = 0; f < faces.size() && t0 < 0; ++f)
                if (!dead[f] && faces[f].size() == 3 && !stuck.count(int(f))) t0 = int(f);
            if (t0 < 0) break;
            // Nearest goal through edges that are not features (fewest faces).
            std::unordered_map<int, int> prev{{t0, -1}};
            std::vector<int> queue{t0};
            int goal = -1;
            for (size_t qi = 0; qi < queue.size() && goal < 0 && queue.size() < 200000; ++qi) {
                const int f = queue[qi];
                const auto& F = faces[size_t(f)];
                if (f != t0 && (toOpen ? false : F.size() == 3)) {
                    goal = f;
                    break;
                }
                if (toOpen && (F.size() == 4 || f == t0)) {
                    bool open = false;
                    for (size_t a = 0; a < F.size(); ++a) open = open || twin(F[a], F[(a + 1) % F.size()]) < 0;
                    if (open) {
                        goal = f;
                        break;
                    }
                }
                if (f != t0 && F.size() != 4) continue;
                for (size_t a = 0; a < F.size(); ++a) {
                    const int p = F[a], q = F[(a + 1) % F.size()];
                    const int g = twin(p, q);
                    if (g < 0 || dead[size_t(g)] || prev.count(g) || feature(p, q)) continue;
                    prev[g] = f;
                    queue.push_back(g);
                }
            }
            if (goal < 0) {
                stuck.insert(t0);
                continue;
            }
            std::vector<int> path;
            for (int f = goal; f >= 0; f = prev[f]) path.push_back(f);
            std::reverse(path.begin(), path.end());
            if (!walk(path, toOpen)) stuck.insert(t0);
        }
        stuck.clear();
    }
    std::vector<std::vector<int>> kept;
    int left = 0;
    for (size_t f = 0; f < faces.size(); ++f)
        if (!dead[f] && !faces[f].empty()) {
            if (faces[f].size() == 3) ++left;
            kept.push_back(std::move(faces[f]));
        }
    faces.swap(kept);
    return left;
}

// Card 39T3: the evening out moves points in the surface's tangent plane only (see relaxQuads);
// DNURBS_QUADREMESH_TANGENT=0 moves them straight towards their targets as before (for comparison).
bool tangentOnly()
{
    const char* e = std::getenv("DNURBS_QUADREMESH_TANGENT");
    return !(e && std::string(e) == "0");
}

// One round of evening out a net of quads: each point moved towards the middle of its neighbours and towards the
// corners of squares fitted to its quads (the same size and turn as each quad), half and half; `place` puts it back on
// the surface (or its line). Points `pinned` stay.
void relaxQuads(std::vector<P3>& pts, const std::vector<std::vector<int>>& faces, const std::vector<std::vector<int>>& nb,
                const std::vector<char>& pinned, const std::vector<char>& onLine, double step,
                const std::function<P3(size_t, const P3&)>& place, const std::function<V3(const P3&)>& surfaceNormal,
                const std::vector<double>* size = nullptr)
{
    const size_t np = pts.size();
    std::vector<V3> sqSum(np, V3(0, 0, 0));
    std::vector<int> sqN(np, 0);
    for (const auto& F : faces) {
        if (F.size() != 4) continue;
        V3 c(0, 0, 0), nw(0, 0, 0);
        for (int k = 0; k < 4; ++k) {
            c += vec(pts[size_t(F[size_t(k)])]);
            const P3& p = pts[size_t(F[size_t(k)])];
            const P3& r = pts[size_t(F[size_t((k + 1) % 4)])];
            nw += V3((p.y - r.y) * (p.z + r.z), (p.z - r.z) * (p.x + r.x), (p.x - r.x) * (p.y + r.y));
        }
        c /= 4;
        // The surface's own normal there (not the quad's, which may be turned over): the square fitted to it turns the
        // right way, so a folded quad is pulled flat again.
        const V3 n = surfaceNormal(P3(c));
        if (n.Length() == 0) continue;
        auto J = [&](const V3& v) { return cross(n, v); };  // a quarter turn about n (the way the face turns)
        V3 r(0, 0, 0);
        for (int k = 0; k < 4; ++k) {
            V3 d = vec(pts[size_t(F[size_t(k)])]) - c;
            d -= n * dot(n, d);
            for (int t = 0; t < k; ++t) d = -J(d);  // turned back k quarters
            r += d;
        }
        r /= 4;
        V3 t = r;
        for (int k = 0; k < 4; ++k) {
            sqSum[size_t(F[size_t(k)])] += c + t;
            ++sqN[size_t(F[size_t(k)])];
            t = J(t);
        }
    }
    std::vector<P3> next(pts);
    const bool tangent = tangentOnly();
    for (size_t i = 0; i < np; ++i) {
        if (pinned[i] || nb[i].empty()) continue;
        // The neighbours' middle, each weighted by one over the quads' size wanted between them (AdaptiveSize,
        // DensityPaint): a point is pulled more towards where the quads should be small, so the evening out keeps the
        // change of size instead of making all the same.
        V3 lap(0, 0, 0);
        double wsum = 0;
        for (int j : nb[i]) {
            const double w = size ? 1.0 / std::max(1e-300, (*size)[i] + (*size)[size_t(j)]) : 1.0;
            lap += vec(pts[size_t(j)]) * w;
            wsum += w;
        }
        lap /= wsum;
        V3 target = lap;
        if (!onLine[i] && sqN[i] > 0) target = 0.5 * lap + 0.5 * (sqSum[i] / sqN[i]);
        V3 move = step * (P3(target) - pts[i]);
        // Card 39T3 (39T improvement card 5): in the surface's tangent plane only. Pulled straight to its neighbours'
        // middle a point at a tip (a toe, a finger) went inward each round and was put back on the nearest surface, not
        // on the tip, so tips came out blunt; along the tangent plane the neighbours round a tip balance out. Where the
        // surface turns between the point and its target (more than 25 degrees: a box's edge, a quad as big as a face)
        // it moves straight as before, or it could not get round the edge.
        if (tangent && !onLine[i]) {
            const V3 n = surfaceNormal(pts[i]), m = surfaceNormal(pts[i] + move);
            if (n.Length() > 0 && dot(n, m) > 0.9) move -= n * dot(n, move);
        }
        next[i] = place(i, pts[i] + move);
    }
    pts.swap(next);
}

}  // namespace

// ---------------------------------------------------------------- quadRemesh

namespace {

size_t layoutsAtOnceBytes();  // below: what layouts made at the same time may take

// Card 39T3 (39T improvement card 5): an open edge that runs in steps (a patch cut from a grid along a ragged outline:
// 39T's open_patch) evened out along itself at the quads' size before it becomes a line of the layout. Each step's
// turn was taken as a corner of the result, so the rim followed the steps as teeth and spikes. Along each run of open
// edges the points move to the mean of the rim within about a quad either way (weighted by length, a Gaussian over the
// length along the rim); the rim's real corners stay (where it turns more than 60 degrees between the chords a quad
// back and a quad on, the sharpest there), and so do the ends of a run (a point where open runs meet).
// Only runs that have a turn of more than 35 degrees from edge to edge that is no real corner (what would have been
// taken as a corner) are evened out: a rim already smooth, or a square patch's, is left exactly as it is. A point is
// moved back part way (or not at all) where the move would turn one of its triangles over. Gives how many points moved.
int evenOpenRims(TriMesh& T, double quad)
{
    const size_t nv = T.V.size();
    std::unordered_map<std::uint64_t, int> uses;
    for (const auto& F : T.F)
        for (int k = 0; k < 3; ++k) {
            const int a = F[size_t(k)], b = F[size_t((k + 1) % 3)];
            ++uses[key(std::min(a, b), std::max(a, b))];
        }
    std::vector<std::vector<int>> rimNb(nv);
    for (const auto& [k, n] : uses)
        if (n == 1) {
            const int a = int(k >> 32), b = int(k & 0xffffffffu);
            rimNb[size_t(a)].push_back(b);
            rimNb[size_t(b)].push_back(a);
        }
    // Points on hard lines or guides are not known here; a rim point with other than two rim neighbours ends a run.
    std::vector<char> seen(nv, 0);
    std::vector<P3> moved(T.V);
    int count = 0;
    const double cosRaw = std::cos(35 * ON_PI / 180), cosReal = std::cos(60 * ON_PI / 180);
    for (size_t s0 = 0; s0 < nv; ++s0) {
        if (seen[s0] || rimNb[s0].size() != 2) continue;
        // The loop (or run) through s0, in order.
        std::vector<int> run{int(s0)};
        seen[s0] = 1;
        bool closed = false;
        for (int dir = 0; dir < 2; ++dir) {
            int prev = int(s0), cur = rimNb[s0][size_t(dir)];
            std::vector<int> part;
            while (true) {
                if (cur == int(s0)) {
                    closed = true;
                    break;
                }
                if (seen[size_t(cur)] || rimNb[size_t(cur)].size() != 2) {
                    if (!seen[size_t(cur)]) part.push_back(cur);  // an end (stays)
                    break;
                }
                seen[size_t(cur)] = 1;
                part.push_back(cur);
                const int next = rimNb[size_t(cur)][0] == prev ? rimNb[size_t(cur)][1] : rimNb[size_t(cur)][0];
                prev = cur;
                cur = next;
            }
            if (closed) {
                run.insert(run.end(), part.begin(), part.end());
                break;
            }
            if (dir == 0) std::reverse(part.begin(), part.end()), run.insert(run.begin(), part.begin(), part.end());
            else run.insert(run.end(), part.begin(), part.end());
        }
        const size_t n = run.size();
        if (n < 5) continue;
        auto P = [&](long i) -> const P3& { return T.V[size_t(run[size_t(closed ? ((i % long(n)) + long(n)) % long(n) : i)])]; };
        // Length along the run.
        std::vector<double> at(n + 1, 0);
        for (size_t i = 1; i <= n; ++i) at[i] = at[i - 1] + (i < n || closed ? P(long(i)).DistanceTo(P(long(i) - 1)) : 0);
        const double total = closed ? at[n] : at[n - 1];
        if (total < 2 * quad) continue;
        // The point at length t along the run (wrapping round a loop, clamped on a run).
        auto pointAt = [&](double t) -> P3 {
            if (closed) t = std::fmod(std::fmod(t, total) + total, total);
            else t = std::max(0.0, std::min(total, t));
            const size_t k = size_t(std::upper_bound(at.begin(), at.begin() + long(closed ? n + 1 : n), t) - at.begin());
            const size_t a = std::min(k == 0 ? 0 : k - 1, closed ? n - 1 : n - 2);
            const size_t b = a + 1;
            const double len = at[std::min(b, at.size() - 1)] - at[a];
            const double u = len > 0 ? (t - at[a]) / len : 0;
            return P(long(a)) + u * (P(long(b)) - P(long(a)));
        };
        const double half = quad;  // the chords' length (half a quad saw a step of a grid finer than the quads as a corner)
        std::vector<double> chordTurn(n, 0);
        std::vector<char> rawCorner(n, 0), fixedPt(n, 0);
        for (size_t i = 0; i < n; ++i) {
            if (!closed && (i == 0 || i + 1 == n)) {
                fixedPt[i] = 1;
                continue;
            }
            const V3 d0 = unit(P(long(i)) - P(long(i) - 1)), d1 = unit(P(long(i) + 1) - P(long(i)));
            rawCorner[i] = dot(d0, d1) < cosRaw;
            const V3 c0 = unit(P(long(i)) - pointAt(at[i] - half)), c1 = unit(pointAt(at[i] + half) - P(long(i)));
            chordTurn[i] = dot(c0, c1);
        }
        // Real corners: the sharpest chord turn within a quad, past 60 degrees.
        bool stepped = false;
        for (size_t i = 0; i < n; ++i) {
            if (fixedPt[i] || chordTurn[i] >= cosReal) continue;
            // The sharpest (smallest cosine; the first of equals) within a quad either way.
            bool sharpest = true;
            for (int way = -1; way <= 1 && sharpest; way += 2)
                for (long j = long(i) + way; sharpest; j += way) {
                    if (!closed && (j < 0 || j >= long(n))) break;
                    if (std::abs(j - long(i)) >= long(n)) break;
                    const size_t jj = size_t(((j % long(n)) + long(n)) % long(n));
                    double d = std::abs(at[jj] - at[i]);
                    if (closed) d = std::min(d, total - d);
                    if (d > half) break;
                    sharpest = way < 0 ? chordTurn[jj] > chordTurn[i] : chordTurn[jj] >= chordTurn[i];
                }
            if (sharpest) fixedPt[i] = 1;
        }
        for (size_t i = 0; i < n; ++i) stepped = stepped || (rawCorner[i] && !fixedPt[i]);
        if (!stepped) continue;
        // Evened out between the fixed points: a Gaussian (sigma 0.3 of a quad) over the length along the rim,
        // each point weighted by the rim length it stands for; not across a fixed point.
        const double sigma = 0.3 * quad;
        for (size_t i = 0; i < n; ++i) {
            if (fixedPt[i]) continue;
            V3 sum(0, 0, 0);
            double wsum = 0;
            for (int way = -1; way <= 1; way += 2) {
                for (long j = long(i) + (way > 0 ? 1 : 0); ; j += way) {
                    if (!closed && (j < 0 || j >= long(n))) break;
                    if (closed && std::abs(j - long(i)) >= long(n)) break;
                    const size_t jj = size_t(((j % long(n)) + long(n)) % long(n));
                    double d = at[jj] - at[i];
                    if (closed) {
                        if (way > 0 && j >= long(n)) d += total;
                        if (way < 0 && j < 0) d -= total;
                    }
                    if (std::abs(d) > 3 * sigma) break;
                    const double len = 0.5 * (P(long(jj) - (closed || jj > 0 ? 1 : 0)).DistanceTo(P(long(jj))) +
                                              P(long(jj)).DistanceTo(P(long(jj) + (closed || jj + 1 < n ? 1 : 0))));
                    const double w = std::exp(-0.5 * d * d / (sigma * sigma)) * std::max(len, 1e-12);
                    sum += w * vec(P(long(jj)));
                    wsum += w;
                    if (fixedPt[jj] && jj != i) break;  // up to the fixed point, not past it
                }
            }
            if (wsum > 0) moved[size_t(run[i])] = P3(sum / wsum);
        }
    }
    // Moved, back part way where a triangle would turn over (or shrink to almost nothing).
    std::vector<std::vector<int>> facesOf(nv);
    for (size_t f = 0; f < T.F.size(); ++f)
        for (int v : T.F[f]) facesOf[size_t(v)].push_back(int(f));
    for (size_t i = 0; i < nv; ++i) {
        if (moved[i] == T.V[i]) continue;
        const P3 from = T.V[i];
        for (double t : {1.0, 0.5, 0.25, 0.0}) {
            const P3 p = from + t * (moved[i] - from);
            bool ok = true;
            for (int f : facesOf[i]) {
                const auto& F = T.F[size_t(f)];
                const V3 before = cross(T.V[size_t(F[1])] - T.V[size_t(F[0])], T.V[size_t(F[2])] - T.V[size_t(F[0])]);
                auto q = [&](int v) { return size_t(v) == i ? p : T.V[size_t(v)]; };
                const V3 after = cross(q(F[1]) - q(F[0]), q(F[2]) - q(F[0]));
                ok = ok && dot(before, after) > 0.1 * before.Length() * after.Length() && after.Length() > 0.05 * before.Length();
            }
            if (ok) {
                T.V[i] = p;
                count += t > 0;
                break;
            }
        }
    }
    return count;
}

// One remeshing: `splitAll` lays out quads twice the size and cuts every face into quads; otherwise the quads are laid
// out at their size and the triangles left are paired off (some may stay, where they cannot meet).
QuadRemeshResult quadRemeshPass(const ON_Mesh& input, const QuadRemeshSettings& S, const std::function<bool(double)>& progress,
                                bool splitAll)
{
    QuadRemeshResult R;
    // DNURBS_QUADREMESH_DEBUG: the longest a stage went without asking whether to go on (a window frozen that long, a
    // Cancel not seen that long) is printed with the stage's name.
    const bool gapDebug = std::getenv("DNURBS_QUADREMESH_DEBUG") != nullptr;
    auto askedAt = std::chrono::steady_clock::now();
    double longestGap = 0;
    auto go = [&](double f) {
        if (gapDebug) {
            const auto now = std::chrono::steady_clock::now();
            longestGap = std::max(longestGap, std::chrono::duration<double>(now - askedAt).count());
            askedAt = now;
        }
        return !progress || progress(f);
    };
    auto cancelled = [&] {
        R.ok = false;
        R.why = "Cancelled.";
        return R;
    };
    if (!go(0)) return cancelled();
    // 2026-12-23: the seconds of each stage (QuadRemeshResult::stages), for the command's answer.
    auto stageFrom = std::chrono::steady_clock::now();
    auto stage = [&](const char* name) {
        const auto now = std::chrono::steady_clock::now();
        R.stages.emplace_back(name, std::chrono::duration<double>(now - stageFrom).count());
        if (gapDebug) {
            longestGap = std::max(longestGap, std::chrono::duration<double>(now - askedAt).count());
            if (longestGap > 0.5) std::fprintf(stderr, "  stage '%s': %.2f s, %.2f s of it without asking\n", name, R.stages.back().second, longestGap);
            longestGap = 0;
            askedAt = now;
        }
        stageFrom = now;
    };

    ON_Mesh in(input);
    in.DestroyTopology();
    // The user, 2026-11-17: points at one place made one first (a MeshSphere's seam, a mesh read in as loose faces):
    // otherwise the seam counts as an open edge and the result stays open along it.
    {
        const double size = in.BoundingBox().Diagonal().Length();
        if (size > 0) weldMesh(in, 180, 1e-9 * size);
        in.DestroyTopology();
    }
    unifyMeshNormals(in);
    const bool inputClosed = quadMeshQuality(in).openEdges == 0;
    TriMesh T = trianglesOf(in);
    if (T.F.empty()) {
        R.why = "The mesh has no faces.";
        return R;
    }
    // The user, 2026-11-17: the field lays out quads twice the size (a quarter of the count), each then cut into quads
    // (edge middles and centre), so the result is quads only, every face of it, whatever the layout left.
    const int target = splitAll ? std::max(8, (std::max(8, S.targetQuads) + 3) / 4) : std::max(8, S.targetQuads);
    const double area = areaOf(T);
    const double s0 = std::sqrt(area / target);
    ON_BoundingBox box;
    for (const auto& p : T.V) box.Set(p, box.IsValid());
    const double diag = box.Diagonal().Length();
    const double eps = 1e-9 * std::max(diag, 1e-300);

    // The working mesh: points about a third of a quad apart (no more than about 250 000 of them).
    double h = S.globalLayout && !S.densityPaint && !splitAll ? s0 / 2.4 : s0 / 3;
    // 2026-12-24, tried and not taken: the point-by-point layout at size on the coarser mesh too (s0 / 2.4). The bust of
    // 174,574 faces went from 81 s to 69 s, but that layout then came out different enough on the voxel copy to be
    // kept there over the whole-surface one (it kept the shape better by the rule), and the result was the one with
    // 649 poles instead of 328. Record: docs/commands/quadremesh_speed.md, section 7.
    const double maxPoints = 250000;
    if (area / (0.433 * h * h) / 2 > maxPoints) h = std::sqrt(area / (0.433 * 2 * maxPoints));
    const double wantTris = 2.0 * area / (0.433 * h * h) / 2;
    if (double(T.F.size()) > 3 * wantTris) {
        ReduceSettings rs;
        rs.target = int(std::max(64.0, 1.5 * wantTris));
        rs.keepBoundary = true;
        rs.keepCreases = S.detectHardEdges;
        rs.creaseAngle = S.hardAngle;
        rs.noFlatFaces = false;  // remeshed evenly next: with the rule the reduction stops short and leaves pinched places
        ON_Mesh reduced = reduceMesh(meshOf(T), rs);
        reduced.DestroyTopology();
        TriMesh r = trianglesOf(reduced);
        if (!r.F.empty()) T = std::move(r);
    }
    if (!go(0.1)) return cancelled();
    const int symAxis = S.symmetry >= 1 && S.symmetry <= 3 ? S.symmetry - 1 : -1;
    if (symAxis >= 0) {
        TriMesh half = clipHalf(T, symAxis, eps);
        if (half.F.empty()) {
            R.why = "Nothing of the mesh lies on the positive side of the symmetry plane.";
            return R;
        }
        T = std::move(half);
    }
    // Card 39W2: an uneven input (a CAD mesh's long thin fans and big flat triangles, a reduced scan) made into even
    // triangles of the working edge length first, hard edges kept as edges (their points slide only along them, their
    // corners stay), open edges where they are; refine below then has nothing left to halve. An even input (a sphere,
    // an SDF mesh) goes on as it is.
    const Evenness ev = evennessOf(T);
    if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
        std::fprintf(stderr, "  input %zu triangles: thin %.3f, spread %.2f: %s\n", T.F.size(), ev.thin, ev.spread,
                     ev.uneven() ? "evened out first" : "even enough");
    const bool evened = ev.uneven();
    if (evened) {
        const ON_Mesh m0 = meshOf(T);
        const TriangleTree ref(trianglesOfMeshes({&m0}));
        IsoRemeshSettings is;
        is.length = h;
        is.rounds = 6;
        is.featureAngle = S.detectHardEdges ? S.hardAngle : 0;
        is.project = [&ref, h](const ON_3dPoint& p) {
            const auto n = ref.nearest(p, 4 * h);
            return n.triangle >= 0 ? n.point : p;
        };
        ON_Mesh even = isotropicRemesh(m0, is, [&](double x) { return go(0.1 + 0.02 * x); });
        if (even.m_F.Count() == 0) return cancelled();
        even.DestroyTopology();
        TriMesh e = trianglesOf(even);
        if (!e.F.empty()) T = std::move(e);
    }
    if (!refine(T, h * 4 / 3, [&] { return go(0.12); })) return cancelled();
    if (!go(0.2)) return cancelled();
    stage("working mesh");

    // ---- batch 18 (docs/commands/remesh_retopo.md): guide lines (GuideCurves, polygroup borders). Each is followed by a
    // path of working edges (the cheapest way from point to point near it), whose points are moved onto it; the path's
    // edges then count as feature edges (but are not creased).
    std::unordered_set<std::uint64_t> guideEdges;
    if (!S.guides.empty()) {
        const size_t n0 = T.V.size();
        std::vector<std::vector<int>> nb(n0);
        for (const auto& F : T.F)
            for (int k = 0; k < 3; ++k) {
                nb[size_t(F[size_t(k)])].push_back(F[size_t((k + 1) % 3)]);
                nb[size_t(F[size_t((k + 1) % 3)])].push_back(F[size_t(k)]);
            }
        for (auto& v : nb) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
        Grid vgrid;
        vgrid.cell = h;
        for (size_t i = 0; i < n0; ++i) {
            ON_BoundingBox b;
            b.Set(T.V[i], false);
            vgrid.insert(int(i), b);
        }
        auto nearestVertex = [&](const P3& p) {
            std::vector<int> ids;
            for (int ring = 1; ring <= 64 && ids.empty(); ring *= 2) vgrid.near(p, ring, ids);
            int best = -1;
            double bd = 1e300;
            for (int i : ids)
                if (const double d = p.DistanceToSquared(T.V[size_t(i)]); d < bd) bd = d, best = i;
            return best;
        };
        std::vector<char> moved(n0, 0);
        for (const auto& g0 : S.guides) {
            // The guide on the kept side of the symmetry plane, in runs.
            std::vector<std::vector<P3>> runs(1);
            for (const P3& p : g0) {
                if (symAxis >= 0 && p[symAxis] < -eps) {
                    if (!runs.back().empty()) runs.emplace_back();
                    continue;
                }
                runs.back().push_back(p);
            }
            for (auto& run : runs) {
                if (run.size() < 2) continue;
                const bool closedRun = runs.size() == 1 && run.front().DistanceTo(run.back()) < h;
                auto distTo = [&](const P3& p) {
                    double d = 1e300;
                    for (size_t k = 0; k + 1 < run.size(); ++k) d = std::min(d, p.DistanceTo(closestOnSegment(p, run[k], run[k + 1])));
                    return d;
                };
                auto onRun = [&](const P3& p) {
                    P3 best = p;
                    double d = 1e300;
                    for (size_t k = 0; k + 1 < run.size(); ++k) {
                        const P3 q = closestOnSegment(p, run[k], run[k + 1]);
                        if (const double e = p.DistanceTo(q); e < d) d = e, best = q;
                    }
                    return best;
                };
                // Stations along it about a working edge apart, each at its nearest working point.
                std::vector<int> stations;
                for (size_t k = 0; k + 1 < run.size(); ++k) {
                    const int n = std::max(1, int(std::ceil(run[k].DistanceTo(run[k + 1]) / h)));
                    for (int q = 0; q < n; ++q) {
                        const int v = nearestVertex(run[k] + (double(q) / n) * (run[k + 1] - run[k]));
                        if (v >= 0 && (stations.empty() || stations.back() != v)) stations.push_back(v);
                    }
                }
                if (const int v = nearestVertex(run.back()); v >= 0 && (stations.empty() || stations.back() != v)) stations.push_back(v);
                if (closedRun && stations.size() > 2 && stations.back() != stations.front()) stations.push_back(stations.front());
                // Paths from station to station: cheapest by length, dearer away from the guide.
                std::vector<int> path;
                for (size_t k = 0; k + 1 < stations.size(); ++k) {
                    const int from = stations[k], to = stations[k + 1];
                    if (from == to) continue;
                    std::unordered_map<int, double> cost{{from, 0}};
                    std::unordered_map<int, int> prev;
                    std::vector<std::pair<double, int>> heap{{0, from}};
                    bool found = false;
                    int visits = 0;
                    while (!heap.empty() && visits < 4000) {
                        std::pop_heap(heap.begin(), heap.end(), std::greater<>());
                        const auto [c, u] = heap.back();
                        heap.pop_back();
                        if (c > cost[u]) continue;
                        ++visits;
                        if (u == to) {
                            found = true;
                            break;
                        }
                        for (int w : nb[size_t(u)]) {
                            const double l = T.V[size_t(u)].DistanceTo(T.V[size_t(w)]);
                            const double cw = c + l * (1 + 4 * distTo(T.V[size_t(w)]) / h);
                            auto it = cost.find(w);
                            if (it == cost.end() || cw < it->second) {
                                cost[w] = cw;
                                prev[w] = u;
                                heap.push_back({cw, w});
                                std::push_heap(heap.begin(), heap.end(), std::greater<>());
                            }
                        }
                    }
                    if (!found) continue;
                    std::vector<int> piece;
                    for (int v = to; v != from; v = prev[v]) piece.push_back(v);
                    piece.push_back(from);
                    std::reverse(piece.begin(), piece.end());
                    for (size_t q = 0; q < piece.size(); ++q)
                        if (path.empty() || path.back() != piece[q]) path.push_back(piece[q]);
                }
                // A path that visits a point twice keeps the shortcut (the loop between dropped).
                if (closedRun && path.size() > 2 && path.back() == path.front()) path.pop_back();
                std::vector<int> clean;
                std::unordered_map<int, size_t> at;
                for (int v : path) {
                    auto it = at.find(v);
                    if (it != at.end()) {
                        while (clean.size() > it->second + 1) {
                            at.erase(clean.back());
                            clean.pop_back();
                        }
                        continue;
                    }
                    at[v] = clean.size();
                    clean.push_back(v);
                }
                if (closedRun && clean.size() > 2) clean.push_back(clean.front());
                for (int v : clean)
                    if (!moved[size_t(v)]) {
                        T.V[size_t(v)] = onRun(T.V[size_t(v)]);
                        moved[size_t(v)] = 1;
                    }
                for (size_t q = 0; q + 1 < clean.size(); ++q)
                    if (clean[q] != clean[q + 1]) guideEdges.insert(key(clean[q], clean[q + 1]));
            }
        }
    }

    // Card 39T3: a stepped open rim evened out at the quads' size first (see evenOpenRims); DNURBS_QUADREMESH_RIMS=0 leaves
    // it as it is (for comparison).
    if (!inputClosed && !(std::getenv("DNURBS_QUADREMESH_RIMS") && std::string(std::getenv("DNURBS_QUADREMESH_RIMS")) == "0")) {
        const int rimMoved = evenOpenRims(T, s0);
        if (std::getenv("DNURBS_QUADREMESH_DEBUG")) std::fprintf(stderr, "  stepped open rims: %d points evened out\n", rimMoved);
    }

    // ---- the working mesh's points: neighbours, normals, areas; edges that are hard or open
    const size_t nv = T.V.size();
    std::unordered_map<std::uint64_t, std::vector<int>> edgeFaces;
    edgeFaces.reserve(T.F.size() * 2);
    std::vector<V3> fn(T.F.size());
    Level L0;
    L0.v = T.V;
    L0.n.assign(nv, V3(0, 0, 0));
    L0.area.assign(nv, 0);
    L0.adj.resize(nv);
    for (size_t f = 0; f < T.F.size(); ++f) {
        const auto& F = T.F[f];
        const V3 c = cross(T.V[size_t(F[1])] - T.V[size_t(F[0])], T.V[size_t(F[2])] - T.V[size_t(F[0])]);
        fn[f] = unit(c);
        for (int k = 0; k < 3; ++k) {
            L0.n[size_t(F[size_t(k)])] += c;
            L0.area[size_t(F[size_t(k)])] += c.Length() / 6;
            edgeFaces[key(F[size_t(k)], F[size_t((k + 1) % 3)])].push_back(int(f));
        }
    }
    for (size_t i = 0; i < nv; ++i) {
        L0.n[i] = unit(L0.n[i]);
        if (L0.n[i].Length() == 0) L0.n[i] = V3(0, 0, 1);
    }
    const double cosHard = std::cos(S.hardAngle * ON_PI / 180);
    std::vector<std::vector<int>> featureNb(nv);
    std::unordered_set<std::uint64_t> softEdges;  // feature edges from guides only (not creased)
    std::vector<char> onCut(nv, 0);
    for (const auto& [k, fs] : edgeFaces) {
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        L0.adj[size_t(a)].push_back(b);
        L0.adj[size_t(b)].push_back(a);
        bool feature = fs.size() != 2;
        if (!feature && S.detectHardEdges) feature = dot(fn[size_t(fs[0])], fn[size_t(fs[1])]) < cosHard;
        if (!feature && guideEdges.count(k)) {
            feature = true;
            softEdges.insert(k);
        }
        if (feature) {
            featureNb[size_t(a)].push_back(b);
            featureNb[size_t(b)].push_back(a);
        }
    }
    if (symAxis >= 0)
        for (size_t i = 0; i < nv; ++i) onCut[i] = T.V[i][symAxis] == 0;

    // Kinds of point: free, on a feature line (two feature edges running on), a corner (others).
    std::vector<char> corner(nv, 0);
    std::vector<V3> lineDir(nv, V3(0, 0, 0));
    L0.cdir.assign(nv, V3(0, 0, 0));
    const double cosTurn = std::cos(35 * ON_PI / 180);
    for (size_t i = 0; i < nv; ++i) {
        const auto& fe = featureNb[i];
        if (fe.empty()) continue;
        if (fe.size() == 2) {
            const V3 d0 = unit(T.V[i] - T.V[size_t(fe[0])]), d1 = unit(T.V[size_t(fe[1])] - T.V[i]);
            if (dot(d0, d1) >= cosTurn) {
                lineDir[i] = unit(d0 + d1);
                L0.cdir[i] = lineDir[i];
                continue;
            }
        }
        corner[i] = 1;
        L0.cdir[i] = unit(T.V[size_t(fe[0])] - T.V[i]);
    }
    // Feature lines: chains of feature edges between corners, numbered.
    std::vector<int> lineOf(nv, -1);
    int lines = 0;
    std::vector<char> lineIsCut;
    for (size_t i = 0; i < nv; ++i) {
        if (lineDir[i].Length() == 0 || lineOf[i] >= 0) continue;
        std::vector<int> stack{int(i)};
        lineOf[i] = lines;
        bool cutLine = true;
        while (!stack.empty()) {
            const int a = stack.back();
            stack.pop_back();
            cutLine = cutLine && onCut[size_t(a)];
            for (int b : featureNb[size_t(a)])
                if (lineDir[size_t(b)].Length() > 0 && lineOf[size_t(b)] < 0) {
                    lineOf[size_t(b)] = lines;
                    stack.push_back(b);
                }
        }
        lineIsCut.push_back(cutLine ? 1 : 0);
        ++lines;
    }
    // The user, 2026-11-17: a line closed on itself with no corner (a guide round a cylinder, a rim) gets two of its
    // points pinned as corners for the layout (the furthest from its middle, and the furthest from that): where such a loop runs level with a row of
    // quads for a while, its points merged with the row's and left a slit. Not sharp corners of the result.
    std::vector<char> pinnedCorner(nv, 0);
    {
        std::vector<char> touchesCorner(size_t(lines), 0);
        std::vector<std::vector<int>> members(static_cast<size_t>(lines));
        for (size_t i = 0; i < nv; ++i) {
            if (lineOf[i] < 0) continue;
            members[size_t(lineOf[i])].push_back(int(i));
            for (int b : featureNb[i])
                if (corner[size_t(b)]) touchesCorner[size_t(lineOf[i])] = 1;
        }
        for (int l = 0; l < lines; ++l) {
            const auto& m = members[size_t(l)];
            if (touchesCorner[size_t(l)] || m.size() < 8) continue;
            V3 c(0, 0, 0);
            for (int i : m) c += vec(T.V[size_t(i)]);
            const P3 centre(c / double(m.size()));
            int a = m[0];
            for (int i : m)
                if (T.V[size_t(i)].DistanceTo(centre) > T.V[size_t(a)].DistanceTo(centre)) a = i;
            // Then the furthest from it.
            std::vector<int> pins{a};
            while (pins.size() < 2) {
                int best = -1;
                double bd = -1;
                for (int i : m) {
                    double d = 1e300;
                    for (int q : pins) d = std::min(d, T.V[size_t(i)].DistanceTo(T.V[size_t(q)]));
                    if (d > bd) bd = d, best = i;
                }
                if (best < 0 || bd <= 0) break;
                pins.push_back(best);
            }
            for (int p : pins) {
                corner[size_t(p)] = 1;
                pinnedCorner[size_t(p)] = 1;
                lineDir[size_t(p)] = V3(0, 0, 0);
                lineOf[size_t(p)] = -1;
            }
        }
    }
    // A corner's lines: those of the feature points next to it.
    Surface surf;
    surf.build(T, s0);
    std::unordered_map<std::uint64_t, int> segLineOf;
    std::vector<char> lineHard;  // batch 18: lines with an edge that is hard or open (guide lines are not creased)
    for (size_t i = 0; i < nv; ++i)
        for (int b : featureNb[i]) {
            if (int(i) > b) continue;
            int line = lineOf[i] >= 0 ? lineOf[i] : lineOf[size_t(b)];
            if (line < 0) {
                // A feature edge from corner to corner: a line of its own.
                line = lines++;
                lineIsCut.push_back(onCut[i] && onCut[size_t(b)] ? 1 : 0);
            }
            surf.addSegment(T.V[i], T.V[size_t(b)], line);
            segLineOf[key(int(i), b)] = line;
            if (size_t(line) >= lineHard.size()) lineHard.resize(size_t(line) + 1, 0);
            if (!softEdges.count(key(int(i), b))) lineHard[size_t(line)] = 1;
        }
    std::vector<std::set<int>> cornerLines(nv);
    for (size_t i = 0; i < nv; ++i)
        if (corner[i])
            for (int b : featureNb[i]) cornerLines[i].insert(segLineOf[key(int(i), b)]);

    // ---- curvature: the direction it bends most, and how much
    L0.curv.assign(nv, V3(0, 0, 0));
    L0.curvW.assign(nv, 0);
    std::vector<double> bend(nv, 0);
    std::vector<char> isFeature(nv, 0);
    // Card 39T3 (39T improvement card 5): tips (a toe, a cone's point): where the surface within half a quad of a point
    // turns through more than 100 degrees of angle defect (the sum of 360 degrees less the angles round each point there;
    // a cone of 30 degrees has about 180 at its point, a rounded toe its cap's), the point that sticks out most there
    // (the largest defect of its own). The layout seldom puts a point on one, so the result cut it off by up to a quad;
    // the nearest point of the result is put on it and held (below). Not on hard lines or open edges.
    std::vector<int> tips;
    if (!std::getenv("DNURBS_QUADREMESH_TIPS") || std::string(std::getenv("DNURBS_QUADREMESH_TIPS")) != "0") {
        std::vector<double> defect(nv, 2 * ON_PI);
        for (const auto& F : T.F)
            for (int k = 0; k < 3; ++k) {
                const P3& a = T.V[size_t(F[size_t(k)])];
                const V3 u = unit(T.V[size_t(F[size_t((k + 1) % 3)])] - a), w = unit(T.V[size_t(F[size_t((k + 2) % 3)])] - a);
                defect[size_t(F[size_t(k)])] -= std::acos(std::clamp(dot(u, w), -1.0, 1.0));
            }
        const double r = 0.5 * s0, limit = 100 * ON_PI / 180;
        std::vector<char> taken(nv, 0);
        std::vector<int> order;
        for (size_t i = 0; i < nv; ++i)
            if (defect[i] > 0.1 && featureNb[i].empty()) order.push_back(int(i));
        std::sort(order.begin(), order.end(), [&](int a, int b) { return defect[size_t(a)] > defect[size_t(b)]; });
        std::vector<int> stack, seen;
        std::vector<char> mark(nv, 0);
        for (int i : order) {
            if (taken[size_t(i)]) continue;
            // The points within r of it (through the mesh), their defects summed.
            double sum = 0;
            bool rim = false;
            stack.assign(1, i);
            seen.assign(1, i);
            mark[size_t(i)] = 1;
            while (!stack.empty()) {
                const int a = stack.back();
                stack.pop_back();
                sum += defect[size_t(a)];
                rim = rim || !featureNb[size_t(a)].empty();
                for (int b : L0.adj[size_t(a)])
                    if (!mark[size_t(b)] && T.V[size_t(b)].DistanceTo(T.V[size_t(i)]) <= r) {
                        mark[size_t(b)] = 1;
                        seen.push_back(b);
                        stack.push_back(b);
                    }
            }
            for (int a : seen) mark[size_t(a)] = 0;
            if (rim || sum < limit) continue;
            tips.push_back(i);
            for (int a : seen) taken[size_t(a)] = 1;
        }
        if (std::getenv("DNURBS_QUADREMESH_DEBUG")) std::fprintf(stderr, "  %zu tips\n", tips.size());
    }
    for (size_t i = 0; i < nv; ++i) isFeature[i] = !featureNb[i].empty();
    for (size_t i = 0; i < nv; ++i) {
        const V3& n = L0.n[i];
        const V3 b1 = anyAcross(n), b2 = cross(n, b1);
        double m00 = 0, m01 = 0, m11 = 0, wsum = 0;
        int k = 0;
        for (int j : L0.adj[i]) {
            if (isFeature[size_t(j)] || isFeature[i]) continue;
            const V3 e = T.V[size_t(j)] - T.V[i];
            const double l2 = dot(e, e);
            if (l2 <= 0) continue;
            const double kn = dot(L0.n[size_t(j)] - n, e) / l2;
            const V3 t = across(e, n);
            const double x = dot(t, b1), y = dot(t, b2);
            // Card 39W2: on an evened-out input each edge is weighted by the area of its two faces (sizes still differ
            // there where the surface bends); an input left as it was keeps an equal say for every neighbour (weighting
            // it too moved the layouts of even meshes both ways and turned DensityPaint round in
            // retopo_staged_5_kinds_groups_density).
            double w = 1;
            if (evened) {
                w = 0;
                if (auto it = edgeFaces.find(key(int(i), j)); it != edgeFaces.end())
                    for (int f : it->second) {
                        const auto& F = T.F[size_t(f)];
                        w += cross(T.V[size_t(F[1])] - T.V[size_t(F[0])], T.V[size_t(F[2])] - T.V[size_t(F[0])]).Length();
                    }
                if (!(w > 0)) continue;
            }
            m00 += w * kn * x * x, m01 += w * kn * x * y, m11 += w * kn * y * y;
            wsum += w;
            ++k;
        }
        if (k < 3 || !(wsum > 0)) continue;
        m00 /= wsum, m01 /= wsum, m11 /= wsum;
        const double tr = 0.5 * (m00 + m11), det = std::sqrt(std::max(0.0, 0.25 * (m00 - m11) * (m00 - m11) + m01 * m01));
        const double l1 = tr + det, l2 = tr - det;
        bend[i] = std::max(std::abs(l1), std::abs(l2)) * 2;
        // Eigenvector of l1.
        V3 dir = std::abs(m01) > 1e-30 ? b1 * m01 + b2 * (l1 - m00) : (m00 >= m11 ? b1 : b2);
        L0.curv[i] = unit(dir);
        // The user, 2026-11-17: only where it bends clearly more one way than the other (a sphere's, a blob's flat-ish
        // bumps, give no direction worth following).
        const double anis = std::abs(l1 - l2) / (std::abs(l1) + std::abs(l2) + 1e-300);
        L0.curvW[i] = std::min(1.0, std::abs(l1 - l2) * 2 * s0) * 0.5 * std::clamp((anis - 0.2) / 0.4, 0.0, 1.0);
    }
    // The bending directions smoothed over the surface (as crosses, the strong ones counting most), so the pull on the
    // quads' lines is steady and not the noise of single points.
    if (!go(0.21)) return cancelled();
    for (int pass = 0; pass < 6; ++pass) {
        if (!go(0.22)) return cancelled();
        std::vector<V3> nc(L0.curv);
        std::vector<double> nw(L0.curvW);
        for (size_t i = 0; i < nv; ++i) {
            if (isFeature[i]) continue;
            const V3& n = L0.n[i];
            V3 sum = L0.curvW[i] > 0 ? L0.curv[i] : V3(0, 0, 0);
            double w = L0.curvW[i], wsum = L0.curvW[i];
            int k = 1;
            for (int j : L0.adj[i]) {
                const double wj = L0.curvW[size_t(j)];
                wsum += wj;
                ++k;
                if (wj <= 0) continue;
                const V3 cj = across(L0.curv[size_t(j)], n);
                if (w <= 0 || sum.Length() == 0) {
                    sum = cj, w = wj;
                    continue;
                }
                const auto [a, b] = matchCross(unit(sum), n, cj, n);
                sum = unit(a * w + b * wj);
                w += wj;
            }
            if (w > 0 && sum.Length() > 0) nc[i] = unit(sum);
            nw[i] = wsum / k;
        }
        L0.curv.swap(nc);
        L0.curvW.swap(nw);
    }
    // ---- the quads' size at each point: smaller where it bends (AdaptiveSize), the total kept near the target
    L0.scale.assign(nv, s0);
    const double alpha = std::clamp(S.adaptiveSize, 0.0, 100.0) / 100;
    if (alpha > 0) {
        std::vector<double> sc(nv);
        for (size_t i = 0; i < nv; ++i) sc[i] = 1 / (1 + 3 * alpha * bend[i] * s0);
        for (int it = 0; it < 6; ++it) {
            std::vector<double> nx(sc);
            for (size_t i = 0; i < nv; ++i) {
                double sum = sc[i];
                for (int j : L0.adj[i]) sum += sc[size_t(j)];
                nx[i] = sum / double(L0.adj[i].size() + 1);
            }
            sc.swap(nx);
        }
        double want = 0;
        for (size_t i = 0; i < nv; ++i) want += L0.area[i] / (sc[i] * sc[i] * s0 * s0);
        const double k = std::sqrt(want / (symAxis >= 0 ? 0.5 * target : double(target)));
        for (size_t i = 0; i < nv; ++i) L0.scale[i] = std::clamp(sc[i] * s0 * k, 0.25 * s0, 2 * s0);
    }
    // ---- card 39T4 (39T improvement card 4): the quads' size follows the thickness too. Where the surface comes back
    // on itself within a few quads (a bar or leg round, the rim of a plate, a slot narrower than the quads), both sides
    // fall on the same grid corners and the part closes up or breaks off. The local thickness at each point is the
    // distance along the inward normal to the far side (a closed input), or across a gap along the outward normal (a
    // slot's other wall); only a far side facing back counts (not the next face of an inner corner), and only one the
    // surface reaches round within a few thicknesses (a bar, a rim, a slot's floor), not the far face of a broad plate
    // (its top and bottom never meet: they need no small quads). There the quads are made small enough to go round
    // about five times (0.6 x thickness), the sizes graded so they change gently; by default the count is kept: the
    // rest grows (to 2.5 times the size asked), and only when that is not enough the count goes up, at most to 1.5
    // times the target (past that the thin parts' quads grow too, and the answer says so). ThinParts=Yes (card 39Y) as
    // before: the thin parts round about five times whatever the count, up to four times the target.
    // Only when such parts are 2% of the area or more; DNURBS_QUADREMESH_THICK=0 for only the note (as before 39T4).
    if (!S.densityPaint && !std::getenv("DNURBS_QUADREMESH_NOTHIN")) {
        const auto envNum = [](const char* name, double dflt) {
            const char* e = std::getenv(name);
            return e && *e ? std::atof(e) : dflt;
        };
        const bool thickSizing = envNum("DNURBS_QUADREMESH_THICK", 1) != 0;
        const double kRound = envNum("DNURBS_QUADREMESH_THICK_ROUND", 0.6);   // quad size over thickness
        const double kGeo = envNum("DNURBS_QUADREMESH_THICK_GEO", 2.5);       // reached round within this x thickness
        const double kGrade = envNum("DNURBS_QUADREMESH_THICK_GRADE", 0.5);   // size change per length
        const double kGrow = envNum("DNURBS_QUADREMESH_THICK_GROW", 1.5);     // most count over the target
        const double kBig = envNum("DNURBS_QUADREMESH_THICK_BIG", 2.5);       // largest quad over s0
        std::vector<Triangle3> tt;
        tt.reserve(T.F.size());
        for (const auto& F : T.F) tt.push_back({T.V[size_t(F[0])], T.V[size_t(F[1])], T.V[size_t(F[2])]});
        const TriangleTree tree(std::move(tt));
        const double inf = 1e300;
        // cap: card 39Y's (inward thickness, closed input only, whatever the far side), for ThinParts=Yes and the note
        // when thickness sizing is off. feat / farTri: card 39T4's thickness or gap and the far side's triangle.
        std::vector<double> cap(nv, inf), feat(nv, inf);
        std::vector<int> farTri(nv, -1);
        if (!go(0.23)) return cancelled();
        for (size_t i = 0; i < nv; ++i) {
            if ((i & 4095) == 4095 && !go(0.23)) return cancelled();
            const V3 n = L0.n[i];
            if (!std::isfinite(n.x) || !std::isfinite(n.y) || !std::isfinite(n.z) || n.Length() < 0.5) continue;
            double t = 0;
            int tri = -1;
            if (inputClosed && tree.ray(L0.v[i] - 1e-6 * diag * n, -n, t, &tri) && tri >= 0 && std::isfinite(t) &&
                dot(tree.normal(tri), n) <= -0.5) {
                cap[i] = 0.6 * t;
                feat[i] = t, farTri[i] = tri;
            }
            if (!thickSizing) continue;
            if (tree.ray(L0.v[i] + 1e-6 * diag * n, n, t, &tri) && tri >= 0 && std::isfinite(t) && t > 1e-6 * diag &&
                dot(tree.normal(tri), n) <= -0.5 && t < feat[i])
                feat[i] = t, farTri[i] = tri;
        }
        auto smoothLog = [&](std::vector<double>& c) {
            // Smoothed in log over the neighbours (a single odd ray does not decide alone).
            for (int pass = 0; pass < 3; ++pass) {
                std::vector<double> nx(c);
                for (size_t i = 0; i < nv; ++i) {
                    double s = 0;
                    int k = 0;
                    for (int j : L0.adj[i])
                        if (c[size_t(j)] < inf) s += std::log(c[size_t(j)]), ++k;
                    if (c[i] < inf) s += 2 * std::log(c[i]), k += 2;
                    if (k >= 3) nx[i] = std::exp(s / k);
                }
                c.swap(nx);
            }
        };
        smoothLog(cap);
        // Card 39T4: only where the surface goes round to the far side within kGeo thicknesses (through the working
        // mesh, a search bounded by that length), and only where that matters (thinner than a few quads).
        std::vector<double> tcap(nv, inf);
        if (thickSizing && !S.thinParts) {
            std::vector<double> dist(nv, inf);
            std::vector<int> touched;
            using QE = std::pair<double, int>;
            std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
            for (size_t i = 0; i < nv; ++i) {
                const double t = feat[i];
                // Only where it can matter (the cap under 1.2 x s0); the search bounded (a few thousand points).
                if (!(t < 2 * s0) || farTri[i] < 0) continue;
                const auto& Ft = T.F[size_t(farTri[i])];
                const double R = kGeo * t;
                bool reached = false;
                dist[i] = 0;
                touched.push_back(int(i));
                pq.push({0.0, int(i)});
                size_t visits = 0;
                while (!pq.empty() && !reached && visits < 4000) {
                    const auto [d, a] = pq.top();
                    pq.pop();
                    if (d > dist[size_t(a)]) continue;
                    ++visits;
                    // The far side, or (Symmetry) the cut: the half is open there, and the rims of the cut on both
                    // sides of a seat lying across the plane are as close as the seat is thick.
                    if (a == Ft[0] || a == Ft[1] || a == Ft[2] || onCut[size_t(a)]) reached = true;
                    for (int b : L0.adj[size_t(a)]) {
                        const double nd = d + L0.v[size_t(a)].DistanceTo(L0.v[size_t(b)]);
                        if (nd <= R && nd < dist[size_t(b)]) {
                            if (dist[size_t(b)] == inf) touched.push_back(b);
                            dist[size_t(b)] = nd;
                            pq.push({nd, b});
                        }
                    }
                }
                while (!pq.empty()) pq.pop();
                for (int k : touched) dist[size_t(k)] = inf;
                touched.clear();
                if (reached) tcap[i] = kRound * t;
            }
            smoothLog(tcap);
            // Graded: no size more than kGrade x the distance above a neighbour's (the floor of a slot, the plate next to
            // a bar's foot take the small size over gently).
            for (int pass = 0; pass < 200; ++pass) {
                bool changed = false;
                for (size_t i = 0; i < nv; ++i)
                    for (int j : L0.adj[i]) {
                        const double c = tcap[size_t(j)] + kGrade * L0.v[i].DistanceTo(L0.v[size_t(j)]);
                        if (c < tcap[i] * (1 - 1e-9)) tcap[i] = c, changed = true;
                    }
                if (!changed) break;
            }
        }
        // ThinParts=Yes keeps card 39Y's thickness (every far side, ungraded), so its layout is as before.
        const std::vector<double>& thinCap = thickSizing && !S.thinParts ? tcap : cap;
        double total = 0, thinArea = 0;
        for (size_t i = 0; i < nv; ++i) {
            total += L0.area[i];
            if (thinCap[i] < L0.scale[i]) thinArea += L0.area[i];
        }
        if (total > 0 && thinArea >= 0.02 * total) {
            const double want0 = symAxis >= 0 ? 0.5 * target : double(target);
            const double mul = (symAxis >= 0 ? 2 : 1) * (splitAll ? 4 : 1);
            char b[900];
            if (S.thinParts || !thickSizing) {
                std::vector<double> sc(L0.scale);
                for (size_t i = 0; i < nv; ++i) sc[i] = std::max(std::min(sc[i], thinCap[i]), 0.08 * s0);
                double want = 0;
                for (size_t i = 0; i < nv; ++i) want += L0.area[i] / (sc[i] * sc[i]);
                // ThinParts=Yes: the thin parts' quads small enough to go round them, the rest as laid out; the count goes
                // up, at most to four times the target (all sizes grown alike past that). Card 39Y round 2: keeping the
                // count and only moving quads to the thin parts was tried: on a chair that is all bars it tore the bars
                // (height -47%).
                const double grow = want > 4 * want0 ? std::sqrt(want / (4 * want0)) : 1.0;
                const long would = std::lround(std::min(want, 4 * want0) * mul / 100) * 100;
                if (S.thinParts) {
                    for (size_t i = 0; i < nv; ++i) L0.scale[i] = sc[i] * grow;
                    std::snprintf(b, sizeof b,
                                  "ThinParts: %.0f%% of the surface is thinner than the quads asked for (%.3g across) and got quads small enough to go "
                                  "round it: about %ld quads instead of %d%s.",
                                  100 * thinArea / total, s0 / kRound, would, S.targetQuads,
                                  grow > 1 ? " (held at four times the count asked: the thinnest parts may still close up)" : "");
                } else
                    std::snprintf(b, sizeof b,
                                  "%.0f%% of the surface is thinner than the quads (%.3g across): bars and legs that thin may break up or close, and the "
                                  "result then comes out smaller (check its size). ThinParts=Yes gives them quads small enough to go round them (here "
                                  "about %ld quads, heavier); or ask for a larger TargetQuadCount.",
                                  100 * thinArea / total, s0 / kRound, would);
            } else {
                // The count for the rest grown by k (to kBig x s0 at most) and the thin parts' quads grown by g (1: about
                // five round): first k with g = 1 for the count asked; when the rest at its largest is not enough, g for
                // up to kGrow x the count asked.
                const double lo = 0.08 * s0, hi = kBig * s0;
                auto count = [&](double k, double g) {
                    double c = 0;
                    for (size_t i = 0; i < nv; ++i) {
                        const double sz = std::max(lo, std::min(std::min(L0.scale[i] * k, hi), thinCap[i] * g));
                        c += L0.area[i] / (sz * sz);
                    }
                    return c;
                };
                auto solve = [&](auto f, double a, double z, double goal) {
                    // f falls as its argument grows: the argument in [a, z] where f is goal (z when even that is too many).
                    if (f(z) > goal) return z;
                    if (f(a) <= goal) return a;
                    for (int it = 0; it < 50; ++it) {
                        const double m = std::sqrt(a * z);
                        (f(m) > goal ? a : z) = m;
                    }
                    return z;
                };
                const double kMax = 1e3;
                double k = solve([&](double x) { return count(x, 1.0); }, 1.0, kMax, want0), g = 1;
                const bool over = count(k, 1.0) > want0 * 1.0001;
                if (over) {
                    k = kMax;
                    if (count(k, 1.0) > kGrow * want0) g = solve([&](double x) { return count(kMax, x); }, 1.0, 1e3, kGrow * want0);
                }
                double c = 0;
                for (size_t i = 0; i < nv; ++i) {
                    L0.scale[i] = std::max(lo, std::min(std::min(L0.scale[i] * k, hi), thinCap[i] * g));
                    c += L0.area[i] / (L0.scale[i] * L0.scale[i]);
                }
                // What ThinParts=Yes would give (about five round everywhere).
                double full = 0;
                for (size_t i = 0; i < nv; ++i) {
                    const double sz = std::max(lo, std::min(L0.scale[i], thinCap[i]));
                    full += L0.area[i] / (sz * sz);
                }
                const long now = std::lround(c * mul / 100) * 100;
                if (g > 1.0001)
                    std::snprintf(b, sizeof b,
                                  "%.0f%% of the surface is thinner than the quads (%.3g across): the quads there were made smaller and the rest "
                                  "larger, and the count raised to about %ld; still the thinnest bars got quads %.2g times as big as would go round "
                                  "them five times, so bars and legs may break up or close and the result come out smaller (check its size). "
                                  "ThinParts=Yes gives them quads small enough to go round them (here about %ld quads, heavier); or ask for a "
                                  "larger TargetQuadCount.",
                                  100 * thinArea / total, s0 / kRound, now, g, std::lround(std::min(full, 4 * want0) * mul / 100) * 100);
                else
                    std::snprintf(b, sizeof b,
                                  "%.0f%% of the surface is thinner than the quads (%.3g across, bars, rims and slots): their quads were made small "
                                  "enough to go round them and the rest larger%s (about %ld quads). ThinParts=Yes keeps the rest at its size too (more quads).",
                                  100 * thinArea / total, s0 / kRound, over ? ", the count raised" : ", the count kept", now);
                if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                    std::fprintf(stderr, "  39T4 thickness sizing: k %.3g g %.3g count %.0f (want %.0f, full %.0f)\n", k, g, c, want0, full);
                // The split layout (quads twice the size, cut in four) cannot go round thin parts within the count: its
                // big quads must be as small there as the other layout's, so it would have four times as many there, or
                // with the count held they close up (a generated chair at 2000: 8.8 quads off). Not made then.
                if (splitAll && g > 1.0001) {
                    R.why = "Not made: thin parts.";
                    return R;
                }
            }
            R.note = b;
            if (std::getenv("DNURBS_QUADREMESH_DEBUG")) std::fprintf(stderr, "  %s\n", b);
        }
    }
    // ---- batch 18 (docs/commands/remesh_retopo.md): painted density (DensityPaint): the input's vertex colours, red
    // where the quads should be smaller (up to half the size), blue where larger (up to twice); the total kept near the
    // target.
    if (S.densityPaint && in.HasVertexColors() && in.m_C.Count() == in.m_V.Count()) {
        std::vector<std::array<int, 3>> it;
        Grid tg;
        tg.cell = s0;
        for (int f = 0; f < in.m_F.Count(); ++f) {
            const ON_MeshFace& F = in.m_F[f];
            it.push_back({F.vi[0], F.vi[1], F.vi[2]});
            if (F.IsQuad()) it.push_back({F.vi[0], F.vi[2], F.vi[3]});
        }
        for (size_t t = 0; t < it.size(); ++t) {
            ON_BoundingBox b;
            for (int v : it[t]) b.Set(in.Vertex(v), b.IsValid());
            tg.insert(int(t), b);
        }
        auto dens = [&](int v) {
            const ON_Color c = in.m_C[v];
            return std::clamp((double(c.Red()) - double(c.Blue())) / 255.0, -1.0, 1.0);
        };
        std::vector<double> fac(nv, 1);
        std::vector<int> ids;
        for (size_t i = 0; i < nv; ++i) {
            ids.clear();
            for (int ring = 1; ring <= 8 && ids.empty(); ring *= 2) tg.near(L0.v[i], ring, ids);
            double bd = 1e300, d = 0;
            for (int t : ids) {
                const P3 a = in.Vertex(it[size_t(t)][0]), b = in.Vertex(it[size_t(t)][1]), c = in.Vertex(it[size_t(t)][2]);
                const P3 q = closestOnTriangle(L0.v[i], a, b, c);
                const double e = q.DistanceToSquared(L0.v[i]);
                if (e >= bd) continue;
                bd = e;
                // Barycentric weights of q.
                const double A = cross(b - a, c - a).Length();
                const double wa = A > 0 ? cross(b - q, c - q).Length() / A : 1.0 / 3, wb = A > 0 ? cross(c - q, a - q).Length() / A : 1.0 / 3;
                d = wa * dens(it[size_t(t)][0]) + wb * dens(it[size_t(t)][1]) + std::max(0.0, 1 - wa - wb) * dens(it[size_t(t)][2]);
            }
            fac[i] = std::pow(2.0, -d);
        }
        for (int pass = 0; pass < 4; ++pass) {
            std::vector<double> nx(fac);
            for (size_t i = 0; i < nv; ++i) {
                double sum = fac[i];
                for (int j : L0.adj[i]) sum += fac[size_t(j)];
                nx[i] = sum / double(L0.adj[i].size() + 1);
            }
            fac.swap(nx);
        }
        double want = 0;
        for (size_t i = 0; i < nv; ++i) {
            L0.scale[i] *= fac[i];
            want += L0.area[i] / (L0.scale[i] * L0.scale[i]);
        }
        const double k = std::sqrt(want / (symAxis >= 0 ? 0.5 * target : double(target)));
        for (size_t i = 0; i < nv; ++i) L0.scale[i] = std::clamp(L0.scale[i] * k, 0.2 * s0, 3 * s0);
    }
    if (!go(0.25)) return cancelled();
    stage("curvature and sizes");

    // ---- the levels
    // The user, 2026-11-18: with the global layout one of the two layouts follows the principal curvature much more
    // strongly (a torus or a tube then has no turning point at all), the other keeps the smoother cross; the better is
    // kept (bestLayout).
    if (S.globalLayout && splitAll)
        for (auto& w : L0.curvW) w *= 8;
    std::vector<Level> levels;
    levels.push_back(std::move(L0));
    while (levels.back().v.size() > 64 && levels.size() < 24) {
        Level c = coarser(levels.back());
        if (double(c.v.size()) > 0.9 * double(levels.back().v.size())) {
            levels.back().parent.clear();
            break;
        }
        levels.push_back(std::move(c));
    }
    std::mt19937 rng(7);
    auto orderOf = [&](size_t n) {
        std::vector<int> o(n);
        std::iota(o.begin(), o.end(), 0);
        dn::sameShuffle(o.begin(), o.end(), rng);
        return o;
    };
    const int sweeps = 12;
    // Crosses, coarse to fine.
    for (int l = int(levels.size()) - 1; l >= 0; --l) {
        Level& L = levels[size_t(l)];
        L.q.resize(L.v.size());
        for (size_t i = 0; i < L.v.size(); ++i) {
            if (l == int(levels.size()) - 1) L.q[i] = L.curvW[i] > 0 ? across(L.curv[i], L.n[i]) : anyAcross(L.n[i]);
            else L.q[i] = across(levels[size_t(l) + 1].q[size_t(L.parent[i])], L.n[i]);
        }
        const double at = 0.25 + 0.25 * double(levels.size() - size_t(l)) / double(levels.size());
        if (!smoothCross(L, l == 0 ? 2 * sweeps : sweeps, orderOf(L.v.size()), [&] { return go(at); })) return cancelled();
        if (!go(at)) return cancelled();
    }
    stage("directions");
    // ---- the user, 2026-11-18 ("结构线不够漂亮"): the grid integrated over the whole surface at once (QuadParam.h):
    // each triangle's cross from its points' crosses (along a hard, open or guide edge: that edge), a seamless (u, v)
    // with whole-number steps across its cuts; the grid corner of each point is then the nearest whole-number (u, v).
    // When it fails or folds much, the grid is snapped point by point as before.
    const size_t nfT = T.F.size();
    SeamlessParam gp;
    std::vector<int> vertexCorner(nv, -1);  // a corner (3 * triangle + k) of each point
    bool useGlobal = false;
    if (S.globalLayout) {
        Level& L = levels[0];
        std::unordered_set<std::uint64_t> featureEdge;
        for (size_t i = 0; i < nv; ++i)
            for (int b : featureNb[i]) featureEdge.insert(key(int(i), b));
        SeamlessParamInput pin;
        pin.V = T.V;
        pin.F = T.F;
        pin.dir.resize(nfT);
        pin.dirFixed.assign(nfT, 0);
        pin.step.resize(nfT);
        for (size_t f = 0; f < nfT; ++f) {
            const auto& F = T.F[f];
            const V3& n = fn[f];
            pin.step[f] = (L.scale[size_t(F[0])] + L.scale[size_t(F[1])] + L.scale[size_t(F[2])]) / 3;
            for (int k = 0; k < 3 && !pin.dirFixed[f]; ++k)
                if (featureEdge.count(key(F[size_t(k)], F[size_t((k + 1) % 3)]))) {
                    pin.dir[f] = across(T.V[size_t(F[size_t((k + 1) % 3)])] - T.V[size_t(F[size_t(k)])], n);
                    pin.dirFixed[f] = 1;
                }
            if (pin.dirFixed[f]) continue;
            V3 sum = across(L.q[size_t(F[0])], n);
            double w = 1;
            for (int k = 1; k < 3; ++k) {
                const auto [a, b] = matchCross(sum, n, across(L.q[size_t(F[size_t(k)])], n), n);
                sum = across(a * w + b, n);
                w += 1;
            }
            pin.dir[f] = sum;
        }
        for (size_t i = 0; i < nv; ++i)
            for (int b : featureNb[i])
                if (int(i) < b) pin.isoEdges.emplace_back(int(i), b);
        pin.gridPoint = corner;
        pin.fieldSweeps = 0;
        pin.go = [&] { return go(0.5); };
        pin.directBytes = layoutsAtOnceBytes() / 4;  // the grid's direct solver: a quarter of what layouts may take
        const auto tp = std::chrono::steady_clock::now();
        stage("grid set up");
        gp = seamlessParam(pin);
        stage("grid solved over the whole surface");
        const double tpar = std::chrono::duration<double>(std::chrono::steady_clock::now() - tp).count();
        if (!gp.ok && !go(0.5)) return cancelled();
        useGlobal = gp.ok && double(gp.flipped) <= 0.03 * double(nfT);
        if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
            std::fprintf(stderr, "seamless: ok %d, %.2fs, %d singular, %d cut edges, %d runs, %d whole numbers, %d of %zu flipped, stretch %.3f, iso off %.3f\n", gp.ok, tpar,
                         gp.singularities, gp.cutEdges, gp.chains, gp.integers, gp.flipped, nfT, gp.stretch, gp.isoOff);
    }
    if (useGlobal) {
        Level& L = levels[0];
        L.o.resize(nv);
        for (size_t f = 0; f < nfT; ++f)
            for (int k = 0; k < 3; ++k)
                if (vertexCorner[size_t(T.F[f][size_t(k)])] < 0) vertexCorner[size_t(T.F[f][size_t(k)])] = int(3 * f) + k;
        for (size_t i = 0; i < nv; ++i) {
            L.o[i] = L.v[i];
            const int c = vertexCorner[i];
            if (c < 0) continue;
            // The point at the nearest whole-number (u, v), through the triangle's slope of (u, v).
            const size_t f = size_t(c / 3);
            const auto& F = T.F[f];
            const V3 n = fn[f];
            const double A2 = cross(T.V[size_t(F[1])] - T.V[size_t(F[0])], T.V[size_t(F[2])] - T.V[size_t(F[0])]).Length();
            if (A2 <= 1e-300) continue;
            V3 gu(0, 0, 0), gv(0, 0, 0);
            for (int k = 0; k < 3; ++k) {
                const V3 g = cross(n, T.V[size_t(F[size_t((k + 2) % 3)])] - T.V[size_t(F[size_t((k + 1) % 3)])]) / A2;
                gu += g * gp.uv[3 * f + size_t(k)][0];
                gv += g * gp.uv[3 * f + size_t(k)][1];
            }
            const double a = dot(gu, gu), b = dot(gu, gv), d = dot(gv, gv), det = a * d - b * b;
            if (det <= 1e-300) continue;
            const auto& uv = gp.uv[size_t(c)];
            const double du = std::round(uv[0]) - uv[0], dv = std::round(uv[1]) - uv[1];
            // dp = G^T (G G^T)^-1 duv
            const double x = (d * du - b * dv) / det, y = (-b * du + a * dv) / det;
            L.o[i] = L.v[i] + gu * x + gv * y;
        }
    }
    // Grid corners, coarse to fine.
    for (int l = useGlobal ? -1 : int(levels.size()) - 1; l >= 0; --l) {
        Level& L = levels[size_t(l)];
        L.o.resize(L.v.size());
        for (size_t i = 0; i < L.v.size(); ++i) {
            if (l == int(levels.size()) - 1) {
                L.o[i] = L.v[i];
                continue;
            }
            P3 o = levels[size_t(l) + 1].o[size_t(L.parent[i])];
            o = o - L.n[i] * dot(L.n[i], o - L.v[i]);
            L.o[i] = gridRound(o, L.q[i], cross(L.n[i], L.q[i]), L.v[i], L.scale[i]);
        }
        const double at = 0.5 + 0.3 * double(levels.size() - size_t(l)) / double(levels.size());
        if (!smoothGrid(L, sweeps, orderOf(L.v.size()), l == 0 ? &corner : nullptr, l == 0 ? &lineDir : nullptr, [&] { return go(at); })) return cancelled();
        if (!go(at)) return cancelled();
    }

    // ---- the output: points on one grid corner joined, points a step apart joined by an edge
    Level& L = levels[0];
    UnionFind uf(nv);
    std::vector<std::pair<int, int>> steps;
    std::vector<std::tuple<double, int, int>> same;
    for (const auto& [k, fs] : edgeFaces) {
        const int i = int(k >> 32), j = int(k & 0xffffffffu);
        const size_t I = size_t(i), J = size_t(j);
        if (useGlobal) {
            // The whole-number (u, v) of both ends in one triangle of the edge: the same, or one step apart.
            const size_t f = size_t(fs[0]);
            const auto& F = T.F[f];
            const int ki = F[0] == i ? 0 : F[1] == i ? 1 : 2, kj = F[0] == j ? 0 : F[1] == j ? 1 : 2;
            const auto& a = gp.uv[3 * f + size_t(ki)];
            const auto& b = gp.uv[3 * f + size_t(kj)];
            const long sx = std::lround(std::round(b[0]) - std::round(a[0])), sy = std::lround(std::round(b[1]) - std::round(a[1]));
            const double s = 0.5 * (L.scale[I] + L.scale[J]);
            if (sx == 0 && sy == 0) {
                if (L.o[I].DistanceTo(L.o[J]) < 0.5 * s) same.emplace_back(L.o[I].DistanceTo(L.o[J]), i, j);
            } else if (std::abs(sx) + std::abs(sy) == 1) {
                steps.emplace_back(i, j);
            }
            continue;
        }
        const V3 qi = L.q[I], ti = cross(L.n[I], qi);
        // j's cross turned to match i's.
        const V3 cand[4] = {L.q[J], cross(L.n[J], L.q[J]), -L.q[J], -cross(L.n[J], L.q[J])};
        int bk = 0;
        for (int c = 1; c < 4; ++c)
            if (dot(cand[c], qi) > dot(cand[bk], qi)) bk = c;
        const V3 qj = cand[bk], tj = cross(L.n[J], qj);
        const double s = 0.5 * (L.scale[I] + L.scale[J]);
        const P3 mid = middlePoint(L.v[I], L.n[I], L.v[J], L.n[J]);
        const V3 d0 = mid - L.o[I], d1 = mid - L.o[J];
        const long a0 = long(std::floor(dot(qi, d0) / s)), b0 = long(std::floor(dot(ti, d0) / s));
        const long a1 = long(std::floor(dot(qj, d1) / s)), b1 = long(std::floor(dot(tj, d1) / s));
        double best = 1e300;
        long sx = 0, sy = 0;
        for (int x = 0; x < 4; ++x) {
            const long ia = a0 + (x & 1), ib = b0 + ((x & 2) >> 1);
            const P3 c0 = L.o[I] + qi * (double(ia) * s) + ti * (double(ib) * s);
            for (int y = 0; y < 4; ++y) {
                const long ja = a1 + (y & 1), jb = b1 + ((y & 2) >> 1);
                const P3 c1 = L.o[J] + qj * (double(ja) * s) + tj * (double(jb) * s);
                const double d = c0.DistanceToSquared(c1);
                if (d < best) best = d, sx = ia - ja, sy = ib - jb;
            }
        }
        if (best > 0.36 * s * s) continue;
        if (sx == 0 && sy == 0) {
            // Same corner: joined unless their corners (or their groups') lie apart, where the grid does not run on.
            if (L.o[I].DistanceTo(L.o[J]) < 0.5 * s) same.emplace_back(L.o[I].DistanceTo(L.o[J]), i, j);
        } else if (std::abs(sx) + std::abs(sy) == 1) steps.emplace_back(i, j);
    }
    {
        std::sort(same.begin(), same.end());
        std::vector<V3> csum(nv);
        std::vector<double> ccount(nv, 1);
        for (size_t i = 0; i < nv; ++i) csum[i] = vec(L.o[i]);
        for (const auto& [d, i, j] : same) {
            const int a = uf.find(i), b = uf.find(j);
            if (a == b) continue;
            const P3 ca(csum[size_t(a)] / ccount[size_t(a)]), cb(csum[size_t(b)] / ccount[size_t(b)]);
            const double sc = 0.5 * (L.scale[size_t(i)] + L.scale[size_t(j)]);
            if (ca.DistanceTo(cb) > 0.3 * sc) continue;
            uf.join(a, b);
            const int r = uf.find(a);
            const int other = r == a ? b : a;
            csum[size_t(r)] += csum[size_t(other)];
            ccount[size_t(r)] += ccount[size_t(other)];
        }
    }
    if (!go(0.85)) return cancelled();
    stage("grid point by point");
    std::vector<int> cluster(nv, -1);
    int nc = 0;
    std::vector<int> rootId(nv, -1);
    for (size_t i = 0; i < nv; ++i) {
        const int r = uf.find(int(i));
        if (rootId[size_t(r)] < 0) rootId[size_t(r)] = nc++;
        cluster[i] = rootId[size_t(r)];
    }
    std::vector<V3> cp(size_t(nc), V3(0, 0, 0)), cn(size_t(nc), V3(0, 0, 0));
    std::vector<double> cw(size_t(nc), 0);
    std::vector<int> cCorner(size_t(nc), -1), cLine(size_t(nc), -1);
    std::vector<std::map<int, int>> lineVotes(static_cast<size_t>(nc));
    for (size_t i = 0; i < nv; ++i) {
        const size_t c = size_t(cluster[i]);
        cp[c] += vec(L.o[i]);
        cn[c] += L.n[i];
        cw[c] += 1;
        if (corner[i] && cCorner[c] < 0) cCorner[c] = int(i);
        if (lineOf[i] >= 0) ++lineVotes[c][lineOf[i]];
    }
    std::vector<P3> pts(static_cast<size_t>(nc));
    for (size_t c = 0; c < size_t(nc); ++c) {
        pts[c] = P3(cp[c] / cw[c]);
        cn[c] = unit(cn[c]);
        int bestN = 0;
        for (const auto& [line, n] : lineVotes[c])
            if (n > bestN) bestN = n, cLine[c] = line;
    }
    if (std::getenv("DNURBS_QUADREMESH_DEBUG")) {
        double spread = 0;
        int far = 0, withCorner = 0, withLine = 0;
        for (size_t i = 0; i < nv; ++i) {
            const double d = L.v[i].DistanceTo(pts[size_t(cluster[i])]);
            spread = std::max(spread, d / L.scale[i]);
            far += d > L.scale[i];
        }
        for (size_t c = 0; c < size_t(nc); ++c) withCorner += cCorner[c] >= 0, withLine += cLine[c] >= 0;
        std::fprintf(stderr, "  %d clusters (%d with a corner, %d on a line), %zu steps; farthest member %.2f steps, %d past one\n", nc, withCorner,
                     withLine, steps.size(), spread, far);
    }
    std::vector<std::vector<int>> nb(static_cast<size_t>(nc));
    {
        std::unordered_set<std::uint64_t> seen;
        for (const auto& [i, j] : steps) {
            const int a = cluster[size_t(i)], b = cluster[size_t(j)];
            if (a == b || !seen.insert(key(a, b)).second) continue;
            nb[size_t(a)].push_back(b);
            nb[size_t(b)].push_back(a);
        }
    }
    // Points with one edge (dead ends) taken off, again until none is left.
    {
        std::vector<int> stack;
        for (size_t c = 0; c < size_t(nc); ++c)
            if (nb[c].size() == 1) stack.push_back(int(c));
        while (!stack.empty()) {
            const int c = stack.back();
            stack.pop_back();
            if (nb[size_t(c)].size() != 1) continue;
            const int d = nb[size_t(c)][0];
            nb[size_t(c)].clear();
            auto& dn2 = nb[size_t(d)];
            dn2.erase(std::remove(dn2.begin(), dn2.end(), c), dn2.end());
            if (dn2.size() == 1) stack.push_back(d);
        }
    }
    // Neighbours in order round each point.
    for (size_t c = 0; c < size_t(nc); ++c) {
        const V3 b1 = anyAcross(cn[c]), b2 = cross(cn[c], b1);
        std::vector<std::pair<double, int>> ang;
        for (int d : nb[c]) {
            const V3 e = pts[size_t(d)] - pts[c];
            ang.emplace_back(std::atan2(dot(e, b2), dot(e, b1)), d);
        }
        std::sort(ang.begin(), ang.end());
        for (size_t k = 0; k < ang.size(); ++k) nb[c][k] = ang[k].second;
    }
    // Faces: the loops on the left of each edge.
    std::vector<std::vector<char>> used(static_cast<size_t>(nc));
    for (size_t c = 0; c < size_t(nc); ++c) used[c].assign(nb[c].size(), 0);
    std::vector<std::vector<int>> faces;
    for (size_t c = 0; c < size_t(nc); ++c)
        for (size_t k = 0; k < nb[c].size(); ++k) {
            if (used[c][k]) continue;
            std::vector<int> loop;
            int u = int(c);
            size_t ku = k;
            bool closed = false;
            for (int len = 0; len < 16; ++len) {
                if (used[size_t(u)][ku]) break;
                used[size_t(u)][ku] = 1;
                loop.push_back(u);
                const int v = nb[size_t(u)][ku];
                const auto& nv2 = nb[size_t(v)];
                const size_t at = size_t(std::find(nv2.begin(), nv2.end(), u) - nv2.begin());
                const size_t next = (at + nv2.size() - 1) % nv2.size();
                if (v == int(c) && next == k) {
                    closed = true;
                    break;
                }
                u = v;
                ku = next;
            }
            if (!closed || loop.size() < 3 || loop.size() > 12) continue;
            std::vector<int> sorted(loop);
            std::sort(sorted.begin(), sorted.end());
            if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) continue;
            V3 newell(0, 0, 0), nsum(0, 0, 0);
            for (size_t a = 0; a < loop.size(); ++a) {
                const P3& p = pts[size_t(loop[a])];
                const P3& q = pts[size_t(loop[(a + 1) % loop.size()])];
                newell += V3((p.y - q.y) * (p.z + q.z), (p.z - q.z) * (p.x + q.x), (p.x - q.x) * (p.y + q.y));
                nsum += cn[size_t(loop[a])];
            }
            if (dot(newell, nsum) <= 0) continue;
            splitInto(loop, pts, faces);
        }
    {
        // Points on the input's open edges (and the symmetry cut).
        std::vector<char> onOpen(size_t(nc), 0);
        for (size_t i = 0; i < nv; ++i)
            if (!featureNb[i].empty()) {
                bool open = false;
                for (int b : featureNb[i]) open = open || edgeFaces[key(int(i), b)].size() == 1;
                if (open) onOpen[size_t(cluster[i])] = 1;
            }
        std::vector<int> source(static_cast<size_t>(nc));
        std::iota(source.begin(), source.end(), 0);
        makeManifold(faces, pts, onOpen, source);
        fillGaps(faces, pts, onOpen, source);
        makeManifold(faces, pts, onOpen, source);
        // The copies made take their point's kind.
        for (size_t c = size_t(nc); c < pts.size(); ++c) {
            const int from = source[c];
            cCorner.push_back(from >= 0 ? cCorner[size_t(from)] : -1);
            cLine.push_back(from >= 0 ? cLine[size_t(from)] : -1);
            cn.push_back(from >= 0 ? cn[size_t(from)] : V3(0, 0, 1));
        }
        nc = int(pts.size());
    }
    mergeTriangles(faces, pts);
    if (faces.empty()) {
        R.why = "No quads could be laid out; try a larger TargetQuadCount.";
        return R;
    }
    if (!go(0.9)) return cancelled();
    stage("faces from the grid");

    // ---- points used only; put back on the surface and evened out
    std::vector<int> map(size_t(nc), -1);
    std::vector<P3> outP;
    std::vector<int> outCorner, outLine;
    for (auto& f : faces)
        for (int& c : f) {
            if (map[size_t(c)] < 0) {
                map[size_t(c)] = int(outP.size());
                outP.push_back(pts[size_t(c)]);
                outCorner.push_back(cCorner[size_t(c)]);
                outLine.push_back(cLine[size_t(c)]);
            }
            c = map[size_t(c)];
        }
    const size_t np = outP.size();
    std::vector<std::vector<int>> onb(np);
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) {
            const int x = f[a], y = f[(a + 1) % f.size()];
            onb[size_t(x)].push_back(y);
            onb[size_t(y)].push_back(x);
        }
    for (auto& v : onb) {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    auto place = [&](size_t i, const P3& p) {
        if (outCorner[i] >= 0) return T.V[size_t(outCorner[i])];
        if (outLine[i] >= 0) return surf.onLine(p, outLine[i]);
        return surf.onSurface(p);
    };
    for (size_t i = 0; i < np; ++i) outP[i] = place(i, outP[i]);
    for (int it = 0; it < 4; ++it) {
        std::vector<P3> next(outP);
        for (size_t i = 0; i < np; ++i) {
            if (outCorner[i] >= 0) continue;
            V3 sum(0, 0, 0);
            int k = 0;
            for (int j : onb[i]) {
                if (outLine[i] >= 0 && outLine[size_t(j)] != outLine[i] && outCorner[size_t(j)] < 0) continue;
                if (outLine[i] >= 0 && outCorner[size_t(j)] >= 0 && !cornerLines[size_t(outCorner[size_t(j)])].count(outLine[i])) continue;
                sum += vec(outP[size_t(j)]);
                ++k;
            }
            if (k == 0) continue;
            V3 move = 0.5 * (sum / k - vec(outP[i]));
            // Card 39T3: in the tangent plane (see relaxQuads).
            if (outLine[i] < 0 && tangentOnly()) {
                V3 n, m;
                surf.onSurface(outP[i], &n);
                surf.onSurface(outP[i] + move, &m);
                if (dot(n, m) > 0.9) move -= n * dot(n, move);
            }
            next[i] = place(i, outP[i] + move);
        }
        outP.swap(next);
    }
    if (symAxis >= 0)
        for (size_t i = 0; i < np; ++i)
            if ((outLine[i] >= 0 && lineIsCut[size_t(outLine[i])]) || (outCorner[i] >= 0 && onCut[size_t(outCorner[i])]))
                outP[i][symAxis] = 0;
    // Points that ended at one place (two groups put on the same corner) made one; faces left with fewer than three
    // corners dropped, points no face uses any more too.
    {
        std::map<std::array<double, 3>, int> where;
        std::vector<int> same(np);
        for (size_t i = 0; i < np; ++i) same[i] = where.emplace(std::array<double, 3>{outP[i].x, outP[i].y, outP[i].z}, int(i)).first->second;
        std::vector<std::vector<int>> kept;
        for (auto& f : faces) {
            std::vector<int> g;
            for (int v : f) {
                const int w = same[size_t(v)];
                if (g.empty() || g.back() != w) g.push_back(w);
            }
            while (g.size() > 1 && g.front() == g.back()) g.pop_back();
            std::vector<int> sorted(g);
            std::sort(sorted.begin(), sorted.end());
            if (g.size() >= 3 && std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end()) kept.push_back(std::move(g));
        }
        faces.swap(kept);
        // Batch 18: points made one can leave two faces running along an edge the same way (guide lines meeting at a
        // round corner do): the later one dropped (quads kept first), so the result stays a manifold.
        {
            std::vector<size_t> order(faces.size());
            std::iota(order.begin(), order.end(), size_t(0));
            std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return (faces[a].size() == 4) > (faces[b].size() == 4); });
            std::unordered_set<std::uint64_t> usedWay;
            std::vector<std::vector<int>> sound;
            for (size_t f : order) {
                const auto& F = faces[f];
                bool ok = true;
                for (size_t a = 0; a < F.size() && ok; ++a)
                    ok = !usedWay.count((std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()]));
                if (!ok) continue;
                for (size_t a = 0; a < F.size(); ++a) usedWay.insert((std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()]));
                sound.push_back(F);
            }
            if (sound.size() < faces.size()) {
                // The gap they leave filled again (as the holes before).
                faces.swap(sound);
                std::vector<char> onOpen(outP.size(), 0);
                std::vector<int> source(outP.size());
                std::iota(source.begin(), source.end(), 0);
                const size_t before = outP.size();
                fillGaps(faces, outP, onOpen, source);
                makeManifold(faces, outP, onOpen, source);
                for (size_t c = before; c < outP.size(); ++c) {
                    const int from = source[c];
                    outCorner.push_back(from >= 0 ? outCorner[size_t(from)] : -1);
                    outLine.push_back(from >= 0 ? outLine[size_t(from)] : -1);
                }
            } else {
                faces.swap(sound);
            }
        }
        std::vector<int> renum(outP.size(), -1);
        std::vector<P3> p2;
        std::vector<int> c2, l2;
        for (auto& f : faces)
            for (int& v : f) {
                if (renum[size_t(v)] < 0) {
                    renum[size_t(v)] = int(p2.size());
                    p2.push_back(outP[size_t(v)]);
                    c2.push_back(outCorner[size_t(v)]);
                    l2.push_back(outLine[size_t(v)]);
                }
                v = renum[size_t(v)];
            }
        outP.swap(p2);
        outCorner.swap(c2);
        outLine.swap(l2);
    }
    // ---- the user, 2026-11-17 ("quad remesh 是破面，而且排线太乱"): every face cut into quads, poles taken out where
    // a local change does it, and the net evened out on the input's own surface.
    {
        TriangleTree fine(trianglesOfMeshes({&in}));
        auto placeFine = [&](size_t i, const P3& p) -> P3 {
            if (outCorner[i] >= 0) return T.V[size_t(outCorner[i])];
            if (outLine[i] >= 0) return surf.onLine(p, outLine[i]);
            const auto n = fine.nearest(p);
            return n.triangle >= 0 ? n.point : surf.onSurface(p);
        };
        auto lineBetween = [&](int x, int y) -> int {
            const int lx = outLine[size_t(x)], ly = outLine[size_t(y)], cx = outCorner[size_t(x)], cy = outCorner[size_t(y)];
            if (lx >= 0 && ly >= 0) return lx == ly ? lx : -1;
            if (lx >= 0 && cy >= 0) return cornerLines[size_t(cy)].count(lx) ? lx : -1;
            if (ly >= 0 && cx >= 0) return cornerLines[size_t(cx)].count(ly) ? ly : -1;
            if (cx >= 0 && cy >= 0)
                for (int l : cornerLines[size_t(cx)])
                    if (cornerLines[size_t(cy)].count(l)) return l;
            return -1;
        };
        auto addPoint = [&](const P3& p, int line) {
            outP.push_back(p);
            outCorner.push_back(-1);
            outLine.push_back(line);
            return int(outP.size()) - 1;
        };
        std::map<std::pair<int, int>, int> mids;
        auto middle = [&](int x, int y) {
            const auto k = std::make_pair(std::min(x, y), std::max(x, y));
            if (auto it = mids.find(k); it != mids.end()) return it->second;
            const P3 m = 0.5 * (outP[size_t(x)] + outP[size_t(y)]);
            int line = lineBetween(x, y);
            if (line >= 0 && m.DistanceTo(surf.onLine(m, line)) > 0.25 * s0) line = -1;
            const int v = addPoint(m, line);
            mids.emplace(k, v);
            return v;
        };
        // Stray pieces the layout made (a few faces closed on themselves beside the real surface) dropped: pieces of
        // fewer than 8 faces or under half a percent of the area, the largest always kept.
        {
            UnionFind cu(outP.size());
            for (const auto& F : faces)
                for (size_t a = 1; a < F.size(); ++a) cu.join(F[0], F[a]);
            std::unordered_map<int, std::pair<int, double>> piece;  // root -> faces, area
            double total = 0;
            std::vector<double> fa(faces.size());
            for (size_t f = 0; f < faces.size(); ++f) {
                const auto& F = faces[f];
                V3 nw(0, 0, 0);
                for (size_t a = 0; a < F.size(); ++a) {
                    const P3& p = outP[size_t(F[a])];
                    const P3& r = outP[size_t(F[(a + 1) % F.size()])];
                    nw += V3((p.y - r.y) * (p.z + r.z), (p.z - r.z) * (p.x + r.x), (p.x - r.x) * (p.y + r.y));
                }
                fa[f] = 0.5 * nw.Length();
                total += fa[f];
                auto& pc = piece[cu.find(F[0])];
                ++pc.first;
                pc.second += fa[f];
            }
            int largest = -1;
            for (const auto& [root, pc] : piece)
                if (largest < 0 || pc.second > piece[largest].second) largest = root;
            std::vector<std::vector<int>> kept;
            for (const auto& F : faces) {
                const int root = cu.find(F[0]);
                const auto& pc = piece[root];
                if (root == largest || (pc.first >= 8 && pc.second >= 0.005 * total)) kept.push_back(F);
            }
            faces.swap(kept);
        }
        // A closed input gives a closed result: holes left (where the surface is thinner than a quad, the two sides
        // fall on the same grid corners and their faces are dropped) are closed with a point in the middle and a fan of
        // triangles, which the steps below make quads and lay on the surface.
        if (inputClosed) {
            std::unordered_map<std::uint64_t, int> half;
            for (const auto& F : faces)
                for (size_t a = 0; a < F.size(); ++a) half[(std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()])] = 1;
            std::unordered_map<int, std::vector<int>> holeNext;  // the hole runs each open edge the other way
            for (const auto& F : faces)
                for (size_t a = 0; a < F.size(); ++a) {
                    const int x = F[a], y = F[(a + 1) % F.size()];
                    if (!half.count((std::uint64_t(unsigned(y)) << 32) | unsigned(x))) holeNext[y].push_back(x);
                }
            while (!holeNext.empty()) {
                const int start = holeNext.begin()->first;
                std::vector<int> loop;
                int v = start;
                while (true) {
                    auto it = holeNext.find(v);
                    if (it == holeNext.end() || it->second.empty()) break;
                    const int w = it->second.back();
                    it->second.pop_back();
                    if (it->second.empty()) holeNext.erase(it);
                    loop.push_back(v);
                    v = w;
                    if (v == start || loop.size() > outP.size()) break;
                }
                if (v != start || loop.size() < 3) continue;
                // Card 39Y: with Symmetry the half is open along the cut on purpose (the mirrored half closes it);
                // closing that rim too gave faces in the plane, doubled by the mirror ("The changed SubD would not be
                // valid" on a generated chair). A loop mostly on the cut is left open.
                if (symAxis >= 0) {
                    size_t onPlane = 0;
                    for (int p : loop) onPlane += std::abs(outP[size_t(p)][symAxis]) <= 1e-7 * diag;
                    if (2 * onPlane >= loop.size()) continue;
                }
                V3 c(0, 0, 0);
                for (int p : loop) c += vec(outP[size_t(p)]);
                const int ci = addPoint(P3(c / double(loop.size())), -1);
                for (size_t a = 0; a < loop.size(); ++a) faces.push_back({loop[a], loop[(a + 1) % loop.size()], ci});
            }
        }
        if (splitAll) {
        // Poles taken out of the coarse layout first (its quads), where each change counts four times as much.
        {
            std::vector<char> fx(outP.size(), 0);
            for (size_t i = 0; i < outP.size(); ++i) fx[i] = outCorner[i] >= 0 || outLine[i] >= 0;
            reducePoles(outP, faces, fx);
        }
        std::vector<std::vector<int>> quads;
        quads.reserve(faces.size() * 4);
        for (const auto& F : faces) {
            const size_t n = F.size();
            V3 c(0, 0, 0);
            for (int v : F) c += vec(outP[size_t(v)]);
            const int ci = addPoint(P3(c / double(n)), -1);
            std::vector<int> e(n);
            for (size_t a = 0; a < n; ++a) e[a] = middle(F[a], F[(a + 1) % n]);
            for (size_t a = 0; a < n; ++a) quads.push_back({F[a], e[a], ci, e[(a + n - 1) % n]});
        }
        faces.swap(quads);
        } else {
            // Polygons of more than four sides cut (quads and a triangle), then the triangles paired off.
            std::vector<std::vector<int>> cut;
            for (const auto& F : faces) {
                if (F.size() <= 4) cut.push_back(F);
                else splitInto(F, outP, cut);
            }
            faces.swap(cut);
            pairTriangles(outP, faces, [&](int a, int b) { return lineBetween(a, b) >= 0; }, middle);
        }
        for (size_t i = 0; i < outP.size(); ++i) {
            if ((i & 4095) == 4095 && !go(0.91)) return cancelled();
            outP[i] = placeFine(i, outP[i]);
        }
        if (!go(0.92)) return cancelled();
        stage("quads only, back on the surface");
        std::vector<char> fixed(outP.size(), 0);
        for (size_t i = 0; i < outP.size(); ++i) fixed[i] = outCorner[i] >= 0 || outLine[i] >= 0;
        reducePoles(outP, faces, fixed);
        // Points used only, numbered again.
        {
            std::vector<int> renum(outP.size(), -1);
            std::vector<P3> p2;
            std::vector<int> c2, l2;
            for (auto& f : faces)
                for (int& v : f) {
                    if (renum[size_t(v)] < 0) {
                        renum[size_t(v)] = int(p2.size());
                        p2.push_back(outP[size_t(v)]);
                        c2.push_back(outCorner[size_t(v)]);
                        l2.push_back(outLine[size_t(v)]);
                    }
                    v = renum[size_t(v)];
                }
            outP.swap(p2);
            outCorner.swap(c2);
            outLine.swap(l2);
        }
        if (!go(0.94)) return cancelled();
        stage("poles taken out");
        const size_t n3 = outP.size();
        std::vector<std::vector<int>> rnb(n3);
        for (const auto& f : faces)
            for (size_t a = 0; a < f.size(); ++a) {
                const int x = f[a], y = f[(a + 1) % f.size()];
                rnb[size_t(x)].push_back(y);
                rnb[size_t(y)].push_back(x);
            }
        std::vector<char> pinned(n3, 0), lined(n3, 0);
        for (auto& v : rnb) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
        const auto allNb = rnb;
        std::vector<int> releasedLine(n3, -1);  // the line a point gave up in a fold (untangle)
        // Each line's length: long hard lines (three quads and more) are a shape's real edges; short ones (a voxel
        // groove's noise) may give way in a fold and are not brought back.
        std::vector<double> lineLength(lineHard.size(), 0);
        for (size_t k = 0; k < surf.segs.size(); ++k)
            if (size_t(surf.segLine[k]) < lineLength.size()) lineLength[size_t(surf.segLine[k])] += surf.segs[k][0].DistanceTo(surf.segs[k][1]);
        auto longHard = [&](int l) { return l >= 0 && size_t(l) < lineHard.size() && lineHard[size_t(l)] && lineLength[size_t(l)] >= 3 * s0; };
        for (size_t i = 0; i < n3; ++i) {
            auto& v = rnb[i];
            pinned[i] = outCorner[i] >= 0;
            lined[i] = outLine[i] >= 0;
            if (lined[i]) {
                // Along its line: the neighbours on the same line only.
                std::vector<int> keep;
                for (int j : v)
                    if (outLine[size_t(j)] == outLine[i] ||
                        (outCorner[size_t(j)] >= 0 && cornerLines[size_t(outCorner[size_t(j)])].count(outLine[i])))
                        keep.push_back(j);
                v.swap(keep);
            }
        }
        // The quads' size wanted at each point (from the working mesh's nearest point).
        std::vector<double> wanted(n3, s0);
        {
            Grid vg;
            vg.cell = s0;
            for (size_t i = 0; i < L.v.size(); ++i) {
                ON_BoundingBox b;
                b.Set(L.v[i], false);
                vg.insert(int(i), b);
            }
            std::vector<int> ids;
            for (size_t i = 0; i < n3; ++i) {
                ids.clear();
                for (int ring = 1; ring <= 8 && ids.empty(); ring *= 2) vg.near(outP[i], ring, ids);
                double bd = 1e300;
                for (int k : ids)
                    if (const double d = outP[i].DistanceToSquared(L.v[size_t(k)]); d < bd) bd = d, wanted[i] = L.scale[size_t(k)];
            }
        }
        auto surfaceNormal = [&](const P3& p) -> V3 {
            const auto n = fine.nearest(p);
            return n.triangle >= 0 ? fine.normal(n.triangle) : V3(0, 0, 0);
        };
        // Quads turned over or shrunk to nearly nothing (where the layout crumpled): the points round them (two rings
        // of faces out) put at their neighbours' middle many times while the rest stays, which lays the patch flat
        // and untangled, then all of it evened out together.
        auto facing = [&](const std::vector<int>& F) -> V3 {  // twice its area long (a triangle too: some may be left)
            return cross(outP[size_t(F[2])] - outP[size_t(F[0])], outP[size_t(F.size() > 3 ? F[3] : F[0])] - outP[size_t(F[1])]);
        };
        auto untangle = [&] {
            std::vector<double> areas(faces.size());
            double mean = 0;
            for (size_t f = 0; f < faces.size(); ++f) {
                const auto& F = faces[f];
                const V3 d = facing(F);
                areas[f] = 0.5 * d.Length();
                mean += areas[f];
            }
            mean /= std::max<size_t>(1, faces.size());
            std::vector<char> region(n3, 0);
            int bad = 0;
            // Quads across an edge from one facing more than 90 degrees away (in a narrow groove the nearest surface
            // can be the other wall, so the test against it alone misses a fold there).
            std::vector<char> folded(faces.size(), 0);
            {
                std::unordered_map<std::uint64_t, int> half;
                std::vector<V3> fnm(faces.size());
                for (size_t f = 0; f < faces.size(); ++f) {
                    const auto& F = faces[f];
                    fnm[f] = unit(facing(F));
                    for (size_t a = 0; a < F.size(); ++a)
                        half[(std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()])] = int(f);
                }
                for (size_t f = 0; f < faces.size(); ++f) {
                    const auto& F = faces[f];
                    for (size_t a = 0; a < F.size(); ++a) {
                        auto it = half.find((std::uint64_t(unsigned(F[(a + 1) % F.size()])) << 32) | unsigned(F[a]));
                        if (it != half.end() && dot(fnm[f], fnm[size_t(it->second)]) < 0) folded[f] = 1;
                    }
                }
            }
            for (size_t f = 0; f < faces.size(); ++f) {
                const auto& F = faces[f];
                const V3 d = facing(F);
                P3 c(0, 0, 0);
                for (int v : F) c += outP[size_t(v)];
                c = P3(vec(c) / double(F.size()));
                const V3 n = surfaceNormal(c);
                if (!folded[f] && areas[f] > 0.1 * mean && dot(unit(d), n) > 0.3) continue;
                ++bad;
                // Truly folded (against a neighbour, or turned over), not just tilted or small (a quad round a box's
                // corner): only then a hard line or corner there gives way (no crease through a tangle).
                const bool fold = folded[f] || dot(unit(d), n) < 0;
                for (int v : F) {
                    region[size_t(v)] = 1;
                    if (fold && (outCorner[size_t(v)] >= 0 || outLine[size_t(v)] >= 0)) {
                        if (outLine[size_t(v)] >= 0) releasedLine[size_t(v)] = outLine[size_t(v)];
                        outCorner[size_t(v)] = -1;
                        outLine[size_t(v)] = -1;
                        pinned[size_t(v)] = lined[size_t(v)] = 0;
                        rnb[size_t(v)] = allNb[size_t(v)];
                    }
                }
            }
            if (!bad) return false;
            for (int ring = 0; ring < 2; ++ring) {
                std::vector<char> grown(region);
                for (const auto& F : faces) {
                    bool any = false;
                    for (int v : F) any = any || region[size_t(v)];
                    if (any)
                        for (int v : F) grown[size_t(v)] = 1;
                }
                region.swap(grown);
            }
            for (int it = 0; it < 60; ++it) {
                std::vector<P3> next(outP);
                for (size_t i = 0; i < n3; ++i) {
                    if (!region[i] || pinned[i] || rnb[i].empty()) continue;
                    V3 lap(0, 0, 0);
                    for (int j : rnb[i]) lap += vec(outP[size_t(j)]);
                    next[i] = placeFine(i, P3(lap / double(rnb[i].size())));
                }
                outP.swap(next);
            }
            return true;
        };
        // Sharp corners of the input the layout left without a point (a box whose sides are no whole number of quads),
        // or the untangling gave up where a corner quad folded: the nearest point of the result, within about a quad,
        // takes the corner and goes onto it; the evening out then lays the quads round it.
        auto restoreCorners = [&] {
            int restored = 0;
            std::vector<char> taken(nv, 0);
            for (size_t i = 0; i < n3; ++i)
                if (outCorner[i] >= 0) taken[size_t(outCorner[i])] = 1;
            for (size_t c = 0; c < nv; ++c) {
                if (!corner[c] || taken[c] || cornerLines[c].size() < 2) continue;
                bool real = true;
                for (int l : cornerLines[c]) real = real && longHard(l);
                if (!real) continue;
                int best = -1;
                double bd = 1e300;
                for (size_t i = 0; i < n3; ++i)
                    if (outCorner[i] < 0)
                        if (const double d = outP[i].DistanceTo(T.V[c]); d < bd) bd = d, best = int(i);
                if (best < 0 || bd > 1.25 * wanted[size_t(best)]) continue;
                outCorner[size_t(best)] = int(c);
                outLine[size_t(best)] = -1;
                outP[size_t(best)] = T.V[c];
                pinned[size_t(best)] = 1;
                lined[size_t(best)] = 0;
                taken[c] = 1;
                ++restored;
            }
            return restored;
        };
        for (size_t c = 0; c < nv; ++c) {
            if (!corner[c] || pinnedCorner[c] || cornerLines[c].size() < 2) continue;
            bool real = true;
            for (int l : cornerLines[c]) real = real && longHard(l);
            if (real && !(symAxis >= 0 && onCut[c])) ++R.sharpCorners;
        }
        restoreCorners();
        // Card 39T3: each tip (see `tips`) gets the nearest free point of the result within two quads, put on it and held.
        for (int t : tips) {
            int best = -1;
            double bd = 1e300;
            for (size_t i = 0; i < n3; ++i)
                if (!pinned[i] && !lined[i])
                    if (const double d = outP[i].DistanceTo(T.V[size_t(t)]); d < bd) bd = d, best = int(i);
            if (best < 0 || bd > 2 * wanted[size_t(best)]) continue;
            if (std::getenv("DNURBS_QUADREMESH_DEBUG")) std::fprintf(stderr, "  tip held, %.2f quads from the nearest point\n", bd / wanted[size_t(best)]);
            outP[size_t(best)] = T.V[size_t(t)];
            pinned[size_t(best)] = 1;
        }
        for (int round = 0; round < 3; ++round) {
            const bool fixedSome = untangle();
            if (!go(0.95)) return cancelled();
            for (int it = 0; it < 8; ++it) {
                relaxQuads(outP, faces, rnb, pinned, lined, 0.6, placeFine, surfaceNormal, &wanted);
                if (!go(0.95)) return cancelled();
            }
            if (!fixedSome && round > 0) break;
        }
        // Points of long hard lines (three quads and more: a box's edges, not the short noisy lines of a voxel groove)
        // that gave their line up in a fold go back onto it, so the corners above have their creases again.
        {
            bool back = false;
            for (size_t i = 0; i < n3; ++i) {
                const int l = releasedLine[i];
                if (outCorner[i] >= 0 || outLine[i] >= 0 || !longHard(l)) continue;
                outLine[i] = l;
                outP[i] = surf.onLine(outP[i], l);
                lined[i] = 1;
                back = true;
            }
            if (back)
                for (size_t i = 0; i < n3; ++i) {
                    if (!lined[i]) continue;
                    std::vector<int> keep;
                    for (int j : allNb[i])
                        if (outLine[size_t(j)] == outLine[i] ||
                            (outCorner[size_t(j)] >= 0 && cornerLines[size_t(outCorner[size_t(j)])].count(outLine[i])))
                            keep.push_back(j);
                    rnb[i].swap(keep);
                }
            if (restoreCorners() > 0 || back)
                for (int it = 0; it < 6; ++it) {
                    relaxQuads(outP, faces, rnb, pinned, lined, 0.5, placeFine, surfaceNormal, &wanted);
                    if (!go(0.95)) return cancelled();
                }
        }
        // Guide lines (GuideCurves, polygroup borders) where the layout left no point of the line near them (a slit,
        // where the guide ran level with a row of quads): bridged by the cheapest way along the result's edges
        // (dearer away from the guide), its points put on the guide and held while the rest is evened out again.
        if (!S.guides.empty()) {
            double meanEdge = 0;
            int ne = 0;
            for (size_t i = 0; i < n3; ++i)
                for (int j : allNb[i]) meanEdge += outP[i].DistanceTo(outP[size_t(j)]), ++ne;
            meanEdge = ne ? meanEdge / ne : s0;
            Grid pg;
            pg.cell = meanEdge;
            for (size_t i = 0; i < n3; ++i) {
                ON_BoundingBox b;
                b.Set(outP[i], false);
                pg.insert(int(i), b);
            }
            std::vector<char> onGuide(n3, 0);
            bool bridged = false;
            for (const auto& g0 : S.guides) {
                std::vector<std::vector<P3>> runs(1);
                for (const P3& p : g0) {
                    if (symAxis >= 0 && p[symAxis] < -1e-9 * diag) {
                        if (!runs.back().empty()) runs.emplace_back();
                        continue;
                    }
                    runs.back().push_back(p);
                }
                for (const auto& run : runs) {
                    if (run.size() < 2) continue;
                    auto onRun = [&](const P3& p, double* dist) {
                        P3 best = p;
                        double d = 1e300;
                        for (size_t k = 0; k + 1 < run.size(); ++k) {
                            const P3 q = closestOnSegment(p, run[k], run[k + 1]);
                            if (const double e = p.DistanceTo(q); e < d) d = e, best = q;
                        }
                        if (dist) *dist = d;
                        return best;
                    };
                    // Stations about an edge apart; each with its nearest point of a line (lined), or none near.
                    std::vector<P3> at;
                    for (size_t k = 0; k + 1 < run.size(); ++k) {
                        const int n = std::max(1, int(std::ceil(run[k].DistanceTo(run[k + 1]) / meanEdge)));
                        for (int q = 0; q < n; ++q) at.push_back(run[k] + (double(q) / n) * (run[k + 1] - run[k]));
                    }
                    at.push_back(run.back());
                    std::vector<int> lineNear(at.size(), -1);
                    for (size_t k = 0; k < at.size(); ++k) {
                        std::vector<int> ids;
                        pg.near(at[k], 1, ids);
                        double bd = 0.6 * meanEdge;
                        for (int v : ids)
                            if (outLine[size_t(v)] >= 0 || outCorner[size_t(v)] >= 0)
                                if (const double d = outP[size_t(v)].DistanceTo(at[k]); d < bd) bd = d, lineNear[k] = v;
                    }
                    // Each run of stations without one: from the line point before it to the one after.
                    for (size_t k = 0; k < at.size(); ++k) {
                        if (lineNear[k] >= 0) continue;
                        size_t e = k;
                        while (e < at.size() && lineNear[e] < 0) ++e;
                        if (k == 0 || e >= at.size()) {
                            k = e;
                            continue;
                        }
                        const int from = lineNear[k - 1], to = lineNear[e];
                        k = e;
                        if (from == to) continue;
                        std::unordered_map<int, double> cost{{from, 0}};
                        std::unordered_map<int, int> prev;
                        std::vector<std::pair<double, int>> heap{{0, from}};
                        bool found = false;
                        for (int visits = 0; !heap.empty() && visits < 4000; ++visits) {
                            std::pop_heap(heap.begin(), heap.end(), std::greater<>());
                            const auto [c, u] = heap.back();
                            heap.pop_back();
                            if (c > cost[u]) continue;
                            if (u == to) {
                                found = true;
                                break;
                            }
                            for (int w : allNb[size_t(u)]) {
                                double d = 0;
                                onRun(outP[size_t(w)], &d);
                                const double cw = c + outP[size_t(u)].DistanceTo(outP[size_t(w)]) * (1 + 6 * d / meanEdge);
                                auto it = cost.find(w);
                                if (it == cost.end() || cw < it->second) {
                                    cost[w] = cw;
                                    prev[w] = u;
                                    heap.push_back({cw, w});
                                    std::push_heap(heap.begin(), heap.end(), std::greater<>());
                                }
                            }
                        }
                        if (!found) continue;
                        for (int v = prev[to]; v != from; v = prev[v]) {
                            if (outCorner[size_t(v)] >= 0) continue;
                            outP[size_t(v)] = onRun(outP[size_t(v)], nullptr);
                            onGuide[size_t(v)] = 1;
                            bridged = true;
                        }
                    }
                }
            }
            if (bridged) {
                std::vector<char> held(pinned);
                for (size_t i = 0; i < n3; ++i) held[i] = held[i] || onGuide[i] || lined[i];
                for (int it = 0; it < 6; ++it) relaxQuads(outP, faces, rnb, held, lined, 0.5, placeFine, surfaceNormal, &wanted);
            }
        }
        if (symAxis >= 0)
            for (size_t i = 0; i < n3; ++i)
                if ((outLine[i] >= 0 && lineIsCut[size_t(outLine[i])]) || (outCorner[i] >= 0 && onCut[size_t(outCorner[i])]))
                    outP[i][symAxis] = 0;
        // Points that ended at one place (two copies of one sharp corner, a line's points run together) made one, so
        // no edge has no length (a SubD will not take one); a face left with a point twice loses it.
        //
        // Card 39T3 (39T improvement card 6): so too an edge shorter than single precision tells apart (an OBJ or a mesh
        // keeps floats, and a face with two corners at one float place is not a valid face) has its two ends made one, and so has the shortest edge of a face
        // left with next to no area (as quadMeshQuality counts it); faces with a point twice then lose it or go, and the
        // triangles this leaves are paired off into quads again (as after the layout). 39T's box_hole_fillet and
        // machined_part came out with such faces, and their OBJ did not import. Only points joined by an edge are made
        // one (not the two sides of a slot); a result with no such edge or face is left exactly as it is.
        {
            double far = 0;
            for (const P3& p : outP) far = std::max({far, std::abs(p.x), std::abs(p.y), std::abs(p.z)});
            const double tol = std::max(1e-9 * diag, 4e-7 * far);
            UnionFind one(outP.size());
            bool any = false, fresh = false;  // fresh: made one here beyond what is at one place exactly (as before 39T3)
            {
                std::map<std::array<double, 3>, int> where;
                for (size_t i = 0; i < outP.size(); ++i) {
                    const int w = where.emplace(std::array<double, 3>{outP[i].x, outP[i].y, outP[i].z}, int(i)).first->second;
                    if (w != int(i)) one.join(w, int(i)), any = true;
                }
            }
            // DNURBS_QUADREMESH_CLEANUP=0: points at one place exactly only, as before 39T3 (for comparison).
            const char* cleanEnv = std::getenv("DNURBS_QUADREMESH_CLEANUP");
            // Not with Symmetry (fix after 39T3): the triangles paired off again walk to the open cut and put points in
            // its edges, which the mirror then does not meet (a chair frame came out with 74 non-manifold edges); the
            // half is left as before 39T3.
            const bool cleanUp = !(cleanEnv && std::string(cleanEnv) == "0") && symAxis < 0;
            for (const auto& F : faces) {
                if (!cleanUp) break;
                for (size_t a = 0; a < F.size(); ++a)
                    if (outP[size_t(F[a])].DistanceTo(outP[size_t(F[(a + 1) % F.size()])]) <= tol && one.find(F[a]) != one.find(F[(a + 1) % F.size()])) {
                        one.join(F[a], F[(a + 1) % F.size()]);
                        any = fresh = true;
                    }
                V3 nw(0, 0, 0);
                double perim = 0, shortest = 1e300;
                size_t at = 0;
                for (size_t a = 0; a < F.size(); ++a) {
                    const P3& p = outP[size_t(F[a])];
                    const P3& r = outP[size_t(F[(a + 1) % F.size()])];
                    nw += V3((p.y - r.y) * (p.z + r.z), (p.z - r.z) * (p.x + r.x), (p.x - r.x) * (p.y + r.y));
                    const double e = p.DistanceTo(r);
                    perim += e;
                    if (e < shortest) shortest = e, at = a;
                }
                // (A face already losing a point to one made one above is left to that.)
                std::vector<int> roots;
                for (int v : F) roots.push_back(one.find(v));
                std::sort(roots.begin(), roots.end());
                const bool distinct = std::adjacent_find(roots.begin(), roots.end()) == roots.end();
                if (distinct && F.size() >= 3 && nw.Length() * 0.5 <= 1e-6 * perim * perim) {
                    one.join(F[at], F[(at + 1) % F.size()]);
                    any = fresh = true;
                }
            }
            if (any) {
                // Each group of points made one is its first point.
                std::vector<int> same(outP.size());
                std::unordered_map<int, int> keep;  // root -> the point kept
                for (size_t i = 0; i < outP.size(); ++i) keep.emplace(one.find(int(i)), int(i));
                for (size_t i = 0; i < outP.size(); ++i) same[i] = keep[one.find(int(i))];
                int trianglesBefore = 0, trianglesAfter = 0;
                for (const auto& F : faces) trianglesBefore += F.size() == 3;
                std::vector<std::vector<int>> kept;
                for (auto& F : faces) {
                    std::vector<int> g;
                    for (int v : F) {
                        const int w = same[size_t(v)];
                        if (g.empty() || g.back() != w) g.push_back(w);
                    }
                    while (g.size() > 1 && g.front() == g.back()) g.pop_back();
                    std::vector<int> sorted(g);
                    std::sort(sorted.begin(), sorted.end());
                    if (g.size() >= 3 && std::adjacent_find(sorted.begin(), sorted.end()) == sorted.end()) kept.push_back(std::move(g));
                }
                faces.swap(kept);
                for (const auto& F : faces) trianglesAfter += F.size() == 3;
                if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                    std::fprintf(stderr, "  points at one place made one%s: %d more triangles\n", fresh ? " (and short edges, faces without area)" : "",
                                 trianglesAfter - trianglesBefore);
                if (fresh && trianglesAfter > trianglesBefore) {
                    const size_t before = outP.size();
                    pairTriangles(outP, faces, [&](int a, int b) { return lineBetween(a, b) >= 0; }, middle);
                    for (size_t i = before; i < outP.size(); ++i) outP[i] = placeFine(i, outP[i]);
                }
            }
        }
        if (!go(0.97)) return cancelled();
        stage("evened out");
    }
    const size_t np2 = outP.size();

    // ---- creases and corners
    auto onLineOf = [&](size_t i, int line) {
        if (outLine[i] == line) return true;
        return outCorner[i] >= 0 && cornerLines[size_t(outCorner[i])].count(line) > 0;
    };
    for (const auto& f : faces)
        for (size_t a = 0; a < f.size(); ++a) {
            const size_t x = size_t(f[a]), y = size_t(f[(a + 1) % f.size()]);
            int line = outLine[x] >= 0 ? outLine[x] : outLine[y];
            if (line < 0 && outCorner[x] >= 0 && outCorner[y] >= 0) {
                for (int l : cornerLines[size_t(outCorner[x])])
                    if (cornerLines[size_t(outCorner[y])].count(l)) line = l;
            }
            if (line < 0 || lineIsCut[size_t(line)] || !onLineOf(x, line) || !onLineOf(y, line)) continue;
            if (size_t(line) >= lineHard.size() || !lineHard[size_t(line)]) continue;  // a guide line: an edge, no crease
            // The edge's middle on the line too (not a short cut across a face).
            const P3 mid = 0.5 * (outP[x] + outP[y]);
            if (mid.DistanceTo(surf.onLine(mid, line)) > 0.2 * s0) continue;
            R.creases.insert(SubDNet::key(int(x), int(y)));
        }
    for (size_t i = 0; i < np2; ++i)
        if (outCorner[i] >= 0 && !pinnedCorner[size_t(outCorner[i])] && !(symAxis >= 0 && onCut[size_t(outCorner[i])])) {
            // Batch 18: a corner on a guide line stays smooth.
            bool soft = false;
            for (int l : cornerLines[size_t(outCorner[i])]) soft = soft || size_t(l) >= lineHard.size() || !lineHard[size_t(l)];
            if (!soft) R.corners.insert(int(i));
        }

    // ---- the mirrored half
    if (symAxis >= 0) {
        // Card 39Y: the half's open rim along the cut on the plane exactly, so the mirrored half closes it (a generated
        // chair left 120 open edges there: rim points a little off the plane). Only rim points near the plane.
        // Card 39T4: a whole open loop at a time. A loop on the plane (its points' median within 0.75 of the loop's own
        // edge length) is put on it whole (a few rim points further than 0.75 quad were left open: 8-28 open edges on a
        // generated chair at 6000, 106 when bounded at 0.75 quad, 64 at 3 quads; whole: 0); in another loop only points
        // within 0.75 of its own edge length (with thickness sizing its quads may be far smaller than s0: a point
        // 0.75 x s0 off moved onto the plane made a spike). DNURBS_QUADREMESH_RIMSNAP=0: every rim point within
        // 0.75 x s0, as before.
        if (inputClosed) {
            const bool oldSnap = std::getenv("DNURBS_QUADREMESH_RIMSNAP") && std::string(std::getenv("DNURBS_QUADREMESH_RIMSNAP")) == "0";
            std::unordered_map<std::uint64_t, int> uses;
            for (const auto& F : faces)
                for (size_t a = 0; a < F.size(); ++a) ++uses[key(F[a], F[(a + 1) % F.size()])];
            std::vector<int> up(outP.size());
            std::iota(up.begin(), up.end(), 0);
            std::function<int(int)> find = [&](int x) { return up[size_t(x)] == x ? x : up[size_t(x)] = find(up[size_t(x)]); };
            std::vector<std::pair<int, int>> rim;
            for (const auto& [k, n] : uses)
                if (n == 1) {
                    const int a = int(k >> 32), b = int(k & 0xffffffffu);
                    rim.push_back({a, b});
                    up[size_t(find(a))] = find(b);
                }
            std::unordered_map<int, std::vector<int>> loopPts;
            std::unordered_map<int, std::vector<double>> loopLen;
            for (const auto& [a, b] : rim) {
                loopPts[find(a)].push_back(a), loopPts[find(a)].push_back(b);
                loopLen[find(a)].push_back(outP[size_t(a)].DistanceTo(outP[size_t(b)]));
            }
            for (auto& [root, pts] : loopPts) {
                std::sort(pts.begin(), pts.end());
                pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
                auto& L = loopLen[root];
                std::nth_element(L.begin(), L.begin() + std::ptrdiff_t(L.size() / 2), L.end());
                const double edge = L.empty() ? s0 : L[L.size() / 2];
                std::vector<double> off;
                for (int v : pts) off.push_back(std::abs(outP[size_t(v)][symAxis]));
                std::nth_element(off.begin(), off.begin() + std::ptrdiff_t(off.size() / 2), off.end());
                const bool onPlane = !off.empty() && off[off.size() / 2] < 0.75 * std::min(edge, s0);
                for (int v : pts)
                    if (std::abs(outP[size_t(v)][symAxis]) < (oldSnap ? 0.75 * s0 : onPlane ? 1e300 : 0.75 * std::min(edge, s0))) outP[size_t(v)][symAxis] = 0;
            }
        }
        // Card 54-FIX: a face with every point on the plane (a whole small loop put onto it above) is its own mirror,
        // turned over: the two would give its edges four faces (non-manifold edges and pinched points on a generated
        // chair, "faces that do not join edge to edge" for the SubD). It lies inside the closed whole, so it goes; its
        // edges are then closed by its neighbour on this side and that neighbour's mirror.
        // Two points of this side put onto the plane at the same place (a generated chair: a triangle with two of
        // them, its mirror the same, so no area and a pinched point) are made one, and faces that lose a side to it
        // made smaller (a triangle dropped: its two neighbours then share its remaining side).
        {
            // (the same place to rounding: 1e-9 of a quad, looked up in the cells around)
            const double tol = 1e-9 * s0;
            std::map<std::array<long long, 3>, int> at;
            std::vector<int> same(np2);
            bool merged = false;
            for (size_t i = 0; i < np2; ++i) {
                same[i] = int(i);
                if (outP[i][symAxis] != 0) continue;
                std::array<long long, 3> c;
                for (int k = 0; k < 3; ++k) c[size_t(k)] = std::llround(outP[i][k] / tol);
                int found = -1;
                for (long long dx = -1; dx <= 1 && found < 0; ++dx)
                    for (long long dy = -1; dy <= 1 && found < 0; ++dy)
                        for (long long dz = -1; dz <= 1 && found < 0; ++dz)
                            if (auto it = at.find({c[0] + dx, c[1] + dy, c[2] + dz}); it != at.end() && outP[size_t(it->second)].DistanceTo(outP[i]) <= tol)
                                found = it->second;
                if (found >= 0) same[i] = found, merged = true;
                else at.emplace(c, int(i));
            }
            if (merged) {
                std::vector<std::vector<int>> kept;
                for (auto& F : faces) {
                    std::vector<int> G;
                    for (int v : F) {
                        const int w = same[size_t(v)];
                        if (G.empty() || G.back() != w) G.push_back(w);
                    }
                    while (G.size() > 1 && G.back() == G.front()) G.pop_back();
                    if (G.size() >= 3) kept.push_back(std::move(G));
                }
                faces.swap(kept);
                const auto cr = R.creases;
                R.creases.clear();
                for (const auto& [a, b] : cr)
                    if (same[size_t(a)] != same[size_t(b)]) R.creases.insert(SubDNet::key(same[size_t(a)], same[size_t(b)]));
                const auto co = R.corners;
                R.corners.clear();
                for (int c : co) R.corners.insert(same[size_t(c)]);
            }
        }
        faces.erase(std::remove_if(faces.begin(), faces.end(),
                                   [&](const std::vector<int>& F) {
                                       for (int v : F)
                                           if (outP[size_t(v)][symAxis] != 0) return false;
                                       return true;
                                   }),
                    faces.end());
        // Two faces on the same points (one turned over against the other: a closed pocket of no volume, a generated
        // chair) go together: mirrored, the pocket pinches the point it shares with the plane. A triangle with its
        // points on a line is split into its neighbour, so its mirror is not made.
        {
            std::map<std::vector<int>, int> count;
            for (const auto& F : faces) {
                std::vector<int> k(F);
                std::sort(k.begin(), k.end());
                ++count[k];
            }
            faces.erase(std::remove_if(faces.begin(), faces.end(),
                                       [&](const std::vector<int>& F) {
                                           std::vector<int> k(F);
                                           std::sort(k.begin(), k.end());
                                           return count[k] > 1;
                                       }),
                        faces.end());
            splitLineTriangles(outP, faces, R.creases);
        }
        std::vector<int> mirror(np2);
        for (size_t i = 0; i < np2; ++i) {
            if (outP[i][symAxis] == 0) {
                mirror[i] = int(i);
                continue;
            }
            P3 p = outP[i];
            p[symAxis] = -p[symAxis];
            mirror[i] = int(outP.size());
            outP.push_back(p);
        }
        const size_t nf = faces.size();
        for (size_t f = 0; f < nf; ++f) {
            std::vector<int> m;
            for (auto it = faces[f].rbegin(); it != faces[f].rend(); ++it) m.push_back(mirror[size_t(*it)]);
            faces.push_back(m);
        }
        const auto creases = R.creases;
        for (const auto& [a, b] : creases) R.creases.insert(SubDNet::key(mirror[size_t(a)], mirror[size_t(b)]));
        const auto corners = R.corners;
        for (int c : corners) R.corners.insert(mirror[size_t(c)]);
    }

    R.pts = std::move(outP);
    R.faces = std::move(faces);
    for (const auto& f : R.faces) (f.size() == 4 ? R.quads : f.size() == 3 ? R.triangles : R.others)++;
    R.ok = true;
    stage("finishing");
    go(1);
    return R;
}

}  // namespace

namespace {

// The process's resident memory in bytes (0 where it cannot be read).
size_t residentBytes()
{
#if defined(__APPLE__)
    mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return size_t(info.resident_size);
#elif defined(__linux__)
    long pages = 0, resident = 0;
    if (FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &pages, &resident) != 2) resident = 0;
        std::fclose(f);
    }
    return size_t(resident) * size_t(sysconf(_SC_PAGESIZE));
#elif defined(_WIN32)
    return size_t(dn::winposix::residentBytes());
#else
    return 0;
#endif
}

// Card 39W1: what QuadRemesh may take on top of what the process held when it started, with two layouts made at the
// same time: 60 % of the 1.5 GB a test instance is allowed (the rest is the program itself and room to spare).
constexpr size_t kTwoAtOnceBytes = size_t(900) << 20;

// 2026-12-23 (the user: 174,574 faces to 20,000 quads took 431 s, the layouts one after the other): that limit is a
// test instance's. Sophicfire as the user or an AI client runs it has the machine's memory: a sixth of it for layouts
// made at the same time (900 MB at the least, 8 GB at the most; 4 GB on a 24 GB machine). A test instance (scratch
// settings, DNURBS_SETTINGS_DIR; its harness stops it at 1.5 GB) keeps the 900 MB. DNURBS_QUADREMESH_MEMORY_MB sets
// another.
size_t layoutsAtOnceBytes()
{
    if (const char* e = std::getenv("DNURBS_QUADREMESH_MEMORY_MB"); e && *e) {
        char* end = nullptr;
        const double v = std::strtod(e, &end);
        if (end != e && v > 0) return size_t(v) << 20;
    }
    if (std::getenv("DNURBS_SETTINGS_DIR")) return kTwoAtOnceBytes;
    const double all = physicalMemoryMB();
    return all > 0 ? size_t(std::clamp(all / 6, 900.0, 8192.0)) << 20 : kTwoAtOnceBytes;
}

// Measured on the 39T meshes, both layouts one after the other (scratch driver, card 39W1): a global pass's peak is
// 1.02-1.20 times what the process has grown by when its seamless system is set up (setSeamlessSystemHook); the second
// layout (quads twice the size, a coarser working mesh) adds about 0.4-0.45 of the first (both at once, 39T numbers).
constexpr double kPeakOverSystem = 1.25, kSecondOverFirst = 0.5;
// Earlier, when the first pass's progress reaches one half (working mesh, levels and crosses made, before its seamless
// system), its peak was 4-8 times what it held then; a small one lets the second start right there.
constexpr double kPeakOverHalf = 8;

// The two layouts, at the same time when they fit: `first` on this thread (it tells the progress); the second waits
// until the first has set up its seamless system, then starts beside it when the expected peak of both
// (kPeakOverSystem x what the first holds then, x (1 + kSecondOverFirst)) stays within kTwoAtOnceBytes, else after it.
// `knownPeak` (bytes, 0: none): the peak of passes of the same input measured before (the global pair, for the local
// pair, which takes less); then the second starts at once when 1.5 times it is within kTwoAtOnceBytes. Should the
// process still grow past kTwoAtOnceBytes with both running, the second is stopped and made again alone after. A second
// made after the first is skipped when `skipSecond` says the first is enough (q then says "Not made.").
// DNURBS_QUADREMESH_SEQUENTIAL: always one after the other. Gives the most the process grew by.
double twoPasses(size_t base, std::atomic<bool>& stop, const std::function<QuadRemeshResult(const std::function<bool(double)>&)>& first,
                 const std::function<QuadRemeshResult(const std::function<bool(double)>&)>& second, QuadRemeshResult& r, QuadRemeshResult& q,
                 const std::function<bool(const QuadRemeshResult&)>& skipSecond, bool dbg, double knownPeak = 0,
                 const std::function<bool()>& look = {})
{
    const size_t atOnce = layoutsAtOnceBytes();
    // How the process grows: looked at every 20 ms on a thread of its own while the passes run.
    std::atomic<bool> done{false}, tooBig{false}, secondRunning{false};
    std::atomic<size_t> peak{base};
    std::thread watch([&] {
        while (!done.load()) {
            const size_t rss = residentBytes();
            if (rss > peak.load()) peak = rss;
            if (secondRunning.load() && base > 0 && rss > base && rss - base > atOnce) tooBig = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
    auto grown = [&] { return peak.load() > base ? double(peak.load() - base) : 0.0; };
    // The first pass on this thread; when it has set up its seamless system, what the process has grown by tells
    // whether the second fits beside it.
    std::mutex mu;
    std::condition_variable cv;
    int decided = 0;  // 1: the second starts now; 2: it waits for the first to end
    const bool sequential = std::getenv("DNURBS_QUADREMESH_SEQUENTIAL") != nullptr;
    // early: at one half (only a clear yes decides then); else with the system set up, or when the first ended.
    auto decide = [&](bool firstEnded, bool early) {
        std::lock_guard<std::mutex> lock(mu);
        if (decided) return;
        const double want = (early ? kPeakOverHalf : kPeakOverSystem) * grown() * (1 + kSecondOverFirst);
        const bool fits = !firstEnded && !sequential && base > 0 && want <= double(atOnce);
        if (early && !fits) {
            if (dbg) std::fprintf(stderr, "  first layout holds %.0f MB at one half: not clearly small\n", grown() / 1048576);
            return;
        }
        decided = fits ? 1 : 2;
        if (dbg)
            std::fprintf(stderr, "  first layout holds %.0f MB %s%s: the second %s\n", grown() / 1048576, early ? "at one half" : "with its system set up",
                         firstEnded ? " (ended)" : "", decided == 1 ? "beside it" : "after it");
        cv.notify_all();
    };
    const std::function<bool(double)> firstProgress = [&](double f) {
        if (f >= 0.5) decide(false, true);
        return !stop.load();
    };
    setSeamlessSystemHook([&] { decide(false, false); });
    if (knownPeak > 0 && !sequential && base > 0 && 1.5 * knownPeak <= double(atOnce)) {
        std::lock_guard<std::mutex> lock(mu);
        decided = 1;
        if (dbg) std::fprintf(stderr, "  passes before took %.0f MB: the second beside the first\n", knownPeak / 1048576);
    }
    const std::function<bool(double)> secondProgress = [&](double) { return !stop.load() && !tooBig.load(); };
    bool secondRan = false;
    std::atomic<bool> secondEnded{false};
    std::thread other([&] {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait(lock, [&] { return decided != 0; });
        if (decided != 1) return;
        lock.unlock();
        secondRan = true;
        secondRunning = true;
        q = second(secondProgress);
        secondRunning = false;
        secondEnded = true;
    });
    r = first(firstProgress);
    setSeamlessSystemHook({});
    if (!r.ok && r.why == "Cancelled.") stop = true;
    if (dbg) std::fprintf(stderr, "  first layout ended, %.0f MB at most so far\n", grown() / 1048576);
    decide(true, false);
    // Waiting for the second, the window still answers and can cancel (`look`, on this thread).
    while (look && decided == 1 && !secondEnded.load()) {
        if (!stop.load()) look();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    other.join();
    const bool stopped = secondRan && !q.ok && q.why == "Cancelled.";
    const bool redo = !stop.load() && (!secondRan || stopped);
    if (redo && stopped && dbg) std::fprintf(stderr, "  both at once took more than %zu MB: the second made again alone\n", atOnce >> 20);
    if (redo) {
        if (skipSecond && skipSecond(r)) {
            q = QuadRemeshResult();
            q.why = "Not made.";
        } else {
            q = QuadRemeshResult();
            const std::function<bool(double)> alone = [&](double) { return !stop.load() && (!look || look()); };
            q = second(alone);
        }
    }
    done = true;
    watch.join();
    if (dbg) std::fprintf(stderr, "  the two layouts took %.0f MB at most\n", grown() / 1048576);
    return grown();
}

// Card 39T3 (39T improvement card 3): how well a layout keeps the input's shape, for choosing between layouts (39T:
// machined_part's split layout kept 1 % of the sharp edges where the one at size kept 77 %, and was chosen for its
// tidier lines). Built once per input: its triangles in a tree, points to measure from (its vertices, about 4000 at
// most, and 3000 spread by area), and points along its hard edges (faces meeting at more than the hard angle; with
// DetectHardEdges only).
struct ShapeRef {
    TriangleTree tree;
    std::vector<P3> samples;  // on the input
    std::vector<P3> sharp;    // on its hard edges
    double quad = 0;          // the quads' edge at the target count
};

struct ShapeFit {
    double devMax = 0, devMean = 0;  // both ways, model units
    double sharpKept = -1;           // share of `sharp` within a tenth of an edge of the result's edges (-1: none)
    int foldFaults = 0;              // folded edges that are a fault of the layout (see foldFaults), set by who asks
};

ShapeRef shapeRef(const ON_Mesh& input, const QuadRemeshSettings& S)
{
    ShapeRef R;
    const TriMesh T = trianglesOf(input);
    std::vector<Triangle3> tris;
    tris.reserve(T.F.size());
    std::vector<double> cum;
    double area = 0;
    for (const auto& F : T.F) {
        const P3 &a = T.V[size_t(F[0])], &b = T.V[size_t(F[1])], &c = T.V[size_t(F[2])];
        tris.push_back({a, b, c});
        area += 0.5 * cross(b - a, c - a).Length();
        cum.push_back(area);
    }
    R.quad = std::sqrt(area / std::max(8, S.targetQuads));
    const size_t stride = std::max<size_t>(1, T.V.size() / 4000);
    for (size_t i = 0; i < T.V.size(); i += stride) R.samples.push_back(T.V[i]);
    std::mt19937 rng(39);
    dn::UniformReal U(0, 1);
    for (int k = 0; k < 3000 && area > 0; ++k) {
        const size_t f = std::min(T.F.size() - 1, size_t(std::lower_bound(cum.begin(), cum.end(), U(rng) * area) - cum.begin()));
        double u = U(rng), w = U(rng);
        if (u + w > 1) u = 1 - u, w = 1 - w;
        const auto& F = T.F[f];
        const P3& a = T.V[size_t(F[0])];
        R.samples.push_back(a + u * (T.V[size_t(F[1])] - a) + w * (T.V[size_t(F[2])] - a));
    }
    if (S.detectHardEdges) {
        std::unordered_map<std::uint64_t, std::vector<int>> ef;
        for (size_t f = 0; f < T.F.size(); ++f)
            for (int k = 0; k < 3; ++k) ef[key(T.F[f][size_t(k)], T.F[f][size_t((k + 1) % 3)])].push_back(int(f));
        auto normal = [&](int f, const V3& e) {
            const auto& F = T.F[size_t(f)];
            const V3 n = cross(T.V[size_t(F[1])] - T.V[size_t(F[0])], T.V[size_t(F[2])] - T.V[size_t(F[0])]);
            // A face flat as a line (a CAD mesh leaves some along a fillet's tangent) has no normal to speak of.
            return n.Length() <= 1e-6 * dot(e, e) ? V3(0, 0, 0) : unit(n);
        };
        const double cosHard = std::cos(S.hardAngle * ON_PI / 180);
        std::vector<std::array<P3, 2>> edges;
        double total = 0;
        for (const auto& [k, fs] : ef) {
            if (fs.size() != 2) continue;
            const P3 &a = T.V[size_t(k >> 32)], &b = T.V[size_t(k & 0xffffffffu)];
            const V3 n0 = normal(fs[0], b - a), n1 = normal(fs[1], b - a);
            if (n0.Length() == 0 || n1.Length() == 0 || dot(n0, n1) >= cosHard) continue;
            edges.push_back({a, b});
            total += a.DistanceTo(b);
        }
        for (const auto& e : edges) {
            const int n = std::max(1, int(std::ceil(e[0].DistanceTo(e[1]) / std::max(1e-300, total) * 2000)));
            for (int q = 0; q < n; ++q) R.sharp.push_back(e[0] + ((q + 0.5) / n) * (e[1] - e[0]));
        }
    }
    R.tree = TriangleTree(std::move(tris));
    return R;
}

// 2026-12-23: the folded edges of a layout (two faces turning back on each other, quadMeshQuality) that are a fault of
// the layout. Where the input itself turns back within less than a quad (a rim, a blade, a strand of hair thinner than
// the quads) a layout has one face on each side of it, and that edge counts as folded though nothing is wrong: every
// layout of such a shape has them, and making it again (the local way, from a voxel copy) cannot take them away. On
// the user's bust all eight layouts had 12 to 552 of them. A fold is a fault when one of its two faces lies the wrong
// way round on the input (its normal against the input's under its middle). DNURBS_QUADREMESH_ALLFOLDS: every folded
// edge counts, as before.
int foldFaults(const ShapeRef& ref, const QuadRemeshResult& x)
{
    if (!x.ok || x.faces.empty() || ref.tree.empty()) return 0;
    const size_t nf = x.faces.size();
    std::vector<V3> fn(nf, V3(0, 0, 0));
    for (size_t f = 0; f < nf; ++f) {
        const auto& F = x.faces[f];
        V3 n(0, 0, 0);
        for (size_t a = 1; a + 1 < F.size(); ++a) n += cross(x.pts[size_t(F[a])] - x.pts[size_t(F[0])], x.pts[size_t(F[a + 1])] - x.pts[size_t(F[0])]);
        fn[f] = unit(n);
    }
    std::unordered_map<std::uint64_t, std::array<int, 2>> ef;
    std::vector<std::pair<int, int>> folded;
    for (size_t f = 0; f < nf; ++f) {
        const auto& F = x.faces[f];
        for (size_t a = 0; a < F.size(); ++a) {
            const std::uint64_t k = key(F[a], F[(a + 1) % F.size()]);
            auto it = ef.find(k);
            if (it == ef.end()) {
                ef[k] = {int(f), -1};
            } else if (it->second[1] < 0) {
                it->second[1] = int(f);
                if (dot(fn[size_t(it->second[0])], fn[f]) < -0.5) folded.emplace_back(it->second[0], int(f));
            }
        }
    }
    if (folded.empty()) return 0;
    if (std::getenv("DNURBS_QUADREMESH_ALLFOLDS")) return int(folded.size());
    const auto& tris = ref.tree.triangles();
    // The input's normal under a face's middle, against the face's own.
    auto with = [&](int f) {
        const auto& F = x.faces[size_t(f)];
        P3 c(0, 0, 0);
        for (int v : F) c += x.pts[size_t(v)];
        c = c / double(F.size());
        const auto n = ref.tree.nearest(c);
        if (n.triangle < 0) return 0.0;
        const auto& t = tris[size_t(n.triangle)];
        return dot(fn[size_t(f)], unit(cross(t[1] - t[0], t[2] - t[0])));
    };
    // Which way round the layout is against the input as a whole (an input facing inward is laid out facing outward).
    double sum = 0;
    const size_t stride = std::max<size_t>(1, nf / 2000);
    for (size_t f = 0; f < nf; f += stride) sum += with(int(f));
    const double sign = sum < 0 ? -1 : 1;
    int faults = 0;
    for (const auto& [a, b] : folded)
        if (sign * with(a) < 0.2 || sign * with(b) < 0.2) ++faults;
    return faults;
}

ShapeFit shapeFit(const ShapeRef& ref, const QuadRemeshResult& x)
{
    ShapeFit fit;
    if (!x.ok || x.faces.empty()) return fit;
    // Card 39T3 fix: a point that is not finite means a broken layout: as far off as can be.
    for (const P3& p : x.pts)
        if (!(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z))) {
            fit.devMax = fit.devMean = 1e300;
            fit.sharpKept = ref.sharp.empty() ? -1 : 0;
            return fit;
        }
    std::vector<Triangle3> tris;
    for (const auto& F : x.faces)
        for (size_t a = 1; a + 1 < F.size(); ++a) tris.push_back({x.pts[size_t(F[0])], x.pts[size_t(F[a])], x.pts[size_t(F[a + 1])]});
    const TriangleTree out(std::move(tris));
    double sum = 0;
    size_t n = 0;
    for (const P3& p : ref.samples) {
        const double d = out.nearest(p).distance;
        fit.devMax = std::max(fit.devMax, d);
        sum += d;
        ++n;
    }
    for (const P3& p : x.pts) {
        const double d = ref.tree.nearest(p).distance;
        fit.devMax = std::max(fit.devMax, d);
        sum += d;
        ++n;
    }
    fit.devMean = n ? sum / double(n) : 0;
    if (!ref.sharp.empty()) {
        std::vector<std::pair<int, int>> edges;
        double mean = 0;
        for (const auto& F : x.faces)
            for (size_t a = 0; a < F.size(); ++a) {
                const int u = F[a], v = F[(a + 1) % F.size()];
                if (u < v) {
                    edges.emplace_back(u, v);
                    mean += x.pts[size_t(u)].DistanceTo(x.pts[size_t(v)]);
                }
            }
        mean = edges.empty() ? 1 : mean / double(edges.size());
        Grid g;
        g.cell = std::max(1e-300, mean);
        for (size_t e = 0; e < edges.size(); ++e) {
            ON_BoundingBox b;
            b.Set(x.pts[size_t(edges[e].first)], false);
            b.Set(x.pts[size_t(edges[e].second)], true);
            g.insert(int(e), b);
        }
        std::vector<int> ids;
        size_t kept = 0;
        for (const P3& p : ref.sharp) {
            g.near(p, 1, ids);
            double best = 1e300;
            for (int e : ids)
                best = std::min(best, p.DistanceTo(closestOnSegment(p, x.pts[size_t(edges[size_t(e)].first)], x.pts[size_t(edges[size_t(e)].second)])));
            kept += best <= 0.1 * mean;
        }
        fit.sharpKept = double(kept) / double(ref.sharp.size());
    }
    return fit;
}

// The better of the two layouts (see quadRemesh).
//
// Card 39W1: the two are made at the same time on two threads (as since 2026-11-18) when they fit in memory, else one
// after the other (see twoPasses: 8000 quads of a CAD mesh or of the 39R graph took over 1.5 GB with both at once).
// When the first, made alone, is clearly fine (see `enough`) the second is then not made at all. With the hard lines held
// exactly (DNURBS_QUADREMESH_EXACTLINES, see seamlessParam) and sharp corners (a box), the layout at size is also made
// the local way when that did not happen already: the global layout then seldom comes out poor there, but the local
// way gives a box its eight poles only.
// `base`: the process's resident memory when QuadRemesh started (the budget for two at once counts from there, so a
// second call, on the voxel copy, does not start from the memory the first left resident).
double secondsSince(const std::chrono::steady_clock::time_point& t0)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// The triangles a pass works on, about (quadRemeshPass's working mesh: points a third of a quad apart, 2.4 to a quad's
// edge for the whole-surface grid at size; an input of up to three times that many is not reduced).
double workingTriangles(double area, size_t inputTriangles, int targetQuads, bool global, bool split)
{
    const int target = split ? std::max(8, (std::max(8, targetQuads) + 3) / 4) : std::max(8, targetQuads);
    const double s0 = std::sqrt(area / target);
    double h = global && !split ? s0 / 2.4 : s0 / 3;
    const double maxPoints = 250000;
    if (area / (0.433 * h * h) / 2 > maxPoints) h = std::sqrt(area / (0.433 * 2 * maxPoints));
    const double want = area / (0.433 * h * h);
    return double(inputTriangles) > 3 * want ? 1.5 * want : std::max(double(inputTriangles), 1.15 * want);
}

// What the four layouts of an input take when made at the same time, about, in bytes. Measured on the user's bust
// (174,574 triangles, 20,000 quads; 2026-12-23): a whole-surface pass peaked at 2.8 to 3.4 KB a working triangle, a
// point-by-point one under 1 KB; counted here as 4 KB and 1.5 KB. 2026-12-24: a whole-surface pass also holds its
// grid's factor now (333 MB at 302,106 unknowns, about 1.1 KB a working triangle): 5 KB.
double fourLayoutsBytes(const ON_Mesh& input, const QuadRemeshSettings& S)
{
    const double area = meshFacesArea(input);
    size_t tris = 0;
    for (int f = 0; f < input.m_F.Count(); ++f) tris += input.m_F[f].IsQuad() ? 2 : 1;
    if (!(area > 0) || tris == 0) return 0;
    return 5120.0 * (workingTriangles(area, tris, S.targetQuads, true, false) + workingTriangles(area, tris, S.targetQuads, true, true)) +
           1536.0 * (workingTriangles(area, tris, S.targetQuads, false, false) + workingTriangles(area, tris, S.targetQuads, false, true));
}

// `made` (2026-12-23): every layout pass run, in the order they ended, with its seconds and stages; `together`: they
// were made at the same time (their seconds then add up to more than the whole took).
QuadRemeshResult bestLayoutOf(const ON_Mesh& input, const QuadRemeshSettings& S, const std::function<bool(double)>& progress, double a, double b,
                              size_t base, std::vector<QuadRemeshResult::Timing>& made, bool& together)
{
    together = false;
    const bool dbg = std::getenv("DNURBS_QUADREMESH_DEBUG") != nullptr;
    std::atomic<bool> stop{false};
    std::mutex madeMu;
    auto timed = [&](const char* what, const QuadRemeshSettings& set, const std::function<bool(double)>& prog, bool split) {
        const auto t0 = std::chrono::steady_clock::now();
        QuadRemeshResult x = quadRemeshPass(input, set, prog, split);
        QuadRemeshResult::Timing t{what, secondsSince(t0), x.stages};
        if (!x.ok) t.what += x.why == "Cancelled." ? " (stopped)" : " (not made)";
        std::lock_guard<std::mutex> lock(madeMu);
        made.push_back(std::move(t));
        return x;
    };
    // The progress from this thread only; a false from it stops the other pass too.
    auto part = [&](double from, double to) -> std::function<bool(double)> {
        if (!progress) return [&stop](double) { return !stop.load(); };
        return [&progress, &stop, a, b, from, to](double f) {
            const bool go = progress(a + (b - a) * (from + (to - from) * f));
            if (!go) stop = true;
            return go;
        };
    };
    auto cancelled = [](const QuadRemeshResult& x) { return !x.ok && x.why == "Cancelled."; };
    const bool inputOpen = quadMeshQuality(input).openEdges > 0;
    const int target = std::max(8, S.targetQuads);
    // Card 39T3: the input's shape, to see how well each layout keeps it (see `shapeBad`).
    const ShapeRef ref = shapeRef(input, S);
    std::mutex fitMu;
    std::map<const QuadRemeshResult*, std::pair<size_t, ShapeFit>> fits;  // by result, with its face count (a moved-into result is measured again)
    auto fitOf = [&](const QuadRemeshResult& x) {
        std::lock_guard<std::mutex> lock(fitMu);
        auto it = fits.find(&x);
        if (it != fits.end() && it->second.first == x.faces.size() && !x.faces.empty()) return it->second.second;
        ShapeFit f = shapeFit(ref, x);
        f.foldFaults = foldFaults(ref, x);
        fits[&x] = {x.faces.size(), f};
        return f;
    };
    // 2026-12-23: folds that are the layout's fault only (a fold where the input turns back itself is none).
    auto folds = [&](const QuadRemeshResult& x, const QuadMeshQuality& m) { return m.foldedEdges > 0 ? fitOf(x).foldFaults : 0; };
    // A layout that lost the shape: somewhere further from the input (either way) than half a quad's edge.
    // DNURBS_QUADREMESH_SHAPEPICK=0: layouts chosen as before 39T3 (by tidiness only), for comparison.
    const char* pickEnv = std::getenv("DNURBS_QUADREMESH_SHAPEPICK");
    const bool byShape = !(pickEnv && std::string(pickEnv) == "0");
    auto shapeLost = [&](const QuadRemeshResult& x) { return byShape && x.ok && fitOf(x).devMax > 0.5 * ref.quad; };
    // Of two layouts, `x` is worse at keeping the shape than `y`: it lost it and y did not (or y comes less than half as
    // far from it: humanoid_sdf at 2000, the tidier layouts 2.9 quads off the input somewhere, the local one 0.6),
    // or it kept clearly fewer of the hard edges (a tenth of them).
    auto shapeWorse = [&](const QuadRemeshResult& x, const QuadRemeshResult& y) {
        if (!byShape || !x.ok || !y.ok) return false;
        const ShapeFit fx = fitOf(x), fy = fitOf(y);
        if (shapeLost(x) && (!shapeLost(y) || fy.devMax < 0.5 * fx.devMax)) return true;
        return fx.sharpKept >= 0 && fy.sharpKept >= 0 && fx.sharpKept < fy.sharpKept - 0.1;
    };
    auto good = [&](const QuadRemeshResult& x) {
        if (!x.ok) return false;
        const QuadMeshQuality m = quadMeshQuality(x.pts, x.faces);
        return m.triangles + m.others == 0 && m.meanAngleDev <= 9 && m.meanAspect <= 1.3 && folds(x, m) == 0 && m.closedManifold() && m.valence4Share >= 0.9 &&
               int(x.corners.size()) >= x.sharpCorners && !shapeLost(x);
    };
    // Clearly fine, so the other layout is not made when it had to wait: quads only and sound (an open input may keep
    // its open edges), the count within a tenth of the target, almost every inner point with four edges (99.5 %),
    // corners and quads near square; no sharp corners. Strict: on the 39T benchmark the other layout often won by a
    // little over ones nearly this fine (a sphere at 99.2 %, a torus at 98.5 %).
    const std::function<bool(const QuadRemeshResult&)> enough = [&](const QuadRemeshResult& x) {
        if (!x.ok || x.sharpCorners > 0) return false;
        const QuadMeshQuality m = quadMeshQuality(x.pts, x.faces);
        const bool sound = inputOpen ? m.nonManifoldEdges == 0 && m.pinchedPoints == 0 && m.misorientedEdges == 0 && m.degenerateFaces == 0 : m.closedManifold();
        const double off = std::abs(double(m.faces) - target) / double(target);
        return m.triangles + m.others == 0 && sound && folds(x, m) == 0 && off <= 0.1 && m.valence4Share >= 0.995 && m.meanAngleDev <= 4 &&
               m.meanAspect <= 1.15 && !shapeLost(x);
    };
    // r: quads at their size; q: quads twice the size, each cut in four.
    QuadRemeshResult r, q;
    double reached = 0;
    const std::function<bool(double)> toWhole = part(0, 1);
    const std::function<bool(double)> whole = [&](double f) { return toWhole(reached = f); };
    const std::function<bool()> look = [&] { return toWhole(reached); };
    // 2026-12-23 (the user: 174,574 faces to 20,000 quads took 431 s): the four layouts of an input (the two the
    // whole-surface way, and the two point by point that are compared with them when neither came out well) were made
    // one after the other on a large input; when they fit in the memory layouts may take (layoutsAtOnceBytes) all four
    // are made at the same time, each on a thread of its own. The two point by point are stopped as soon as one of the
    // first two has come out well, and are then not looked at: what is chosen is chosen as before.
    // DNURBS_QUADREMESH_SEQUENTIAL: never.
    QuadRemeshSettings L = S;
    L.globalLayout = false;
    QuadRemeshResult lr, lq;
    bool localsMade = false, askedToStop = false;
    double globalPeak = 0;
    const double fourNeed = S.globalLayout ? fourLayoutsBytes(input, S) : 0;
    const bool four = S.globalLayout && fourNeed > 0 && fourNeed <= double(layoutsAtOnceBytes()) && !std::getenv("DNURBS_QUADREMESH_GLOBALONLY") &&
                      !std::getenv("DNURBS_QUADREMESH_SEQUENTIAL") && !std::getenv("DNURBS_QUADREMESH_EXACTLINES") && std::thread::hardware_concurrency() >= 4;
    if (four) {
        together = true;
        if (dbg) std::fprintf(stderr, "  the four layouts at the same time: about %.0f MB of the %zu MB layouts may take\n", fourNeed / 1048576, layoutsAtOnceBytes() >> 20);
        std::atomic<bool> stopLocals{false}, qDone{false}, lrDone{false}, lqDone{false};
        const std::function<bool(double)> beside = [&](double) { return !stop.load(); };
        const std::function<bool(double)> besideLocal = [&](double) { return !stop.load() && !stopLocals.load(); };
        // 2026-12-24: all four on threads of their own, and this thread only asks whether to go on, every 20 ms (the
        // window answers, a Cancel is seen at once): a layout has stages that go seconds without asking, and with the
        // one at size made on this thread the window stood still that long (6 s measured) and a Cancel waited too.
        std::atomic<double> at{0};
        std::atomic<bool> rDone{false};
        std::thread tr([&] {
            r = timed("whole-surface grid, quads at size", S, [&](double f) {
                at = f;
                return !stop.load();
            }, false);
            rDone = true;
        });
        std::thread tq([&] {
            q = timed("whole-surface grid, quads twice the size cut in four", S, beside, true);
            qDone = true;
        });
        std::thread tlr([&] {
            if (S.localFallback == 1) lr = timed("point-by-point grid, quads at size", L, besideLocal, false);
            lrDone = true;
        });
        std::thread tlq([&] {
            if (S.localFallback == 1) lq = timed("point-by-point grid, quads twice the size cut in four", L, besideLocal, true);
            lqDone = true;
        });
        auto waitFor = [&](const std::atomic<bool>& done) {
            while (!done.load()) {
                if (!stop.load() && !whole(at.load())) stop = true, askedToStop = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
        };
        waitFor(rDone);
        waitFor(qDone);
        localsMade = S.localFallback == 1 && !stop.load() && !good(r) && !good(q);
        if (!localsMade) stopLocals = true;
        waitFor(lrDone);
        waitFor(lqDone);
        tr.join();
        tq.join();
        tlr.join();
        tlq.join();
        if (dbg) std::fprintf(stderr, "  the four layouts done: the process holds %.0f MB more than at the start (not their most: that was higher while they were going)\n", residentBytes() > base ? double(residentBytes() - base) / 1048576 : 0.0);
    } else {
        globalPeak = twoPasses(
            base, stop, [&](const std::function<bool(double)>& hook) { return timed(S.globalLayout ? "whole-surface grid, quads at size" : "point-by-point grid, quads at size", S, [&](double f) { return hook(f) && whole(f); }, false); },
            [&](const std::function<bool(double)>& prog) { return timed(S.globalLayout ? "whole-surface grid, quads twice the size cut in four" : "point-by-point grid, quads twice the size cut in four", S, prog, true); }, r, q, enough, dbg, 0, look);
    }
    if (askedToStop && !cancelled(r)) {  // stopped while the others were waited for: stopped, whatever was already made
        r = QuadRemeshResult();
        r.why = "Cancelled.";
    }
    if (cancelled(r)) return r;
    if (stop.load()) return cancelled(q) ? q : r;
    if (!q.ok && q.why == "Not made.") {
        if (dbg) std::fprintf(stderr, "  kept the layout at size (good enough)\n");
        return r;
    }
    if (dbg)
        std::fprintf(stderr, "  layout at size: %s; %zu corners\n  layout split:   %s; %zu corners\n",
                     r.ok ? describeQuality(quadMeshQuality(r.pts, r.faces)).c_str() : r.why.c_str(), r.corners.size(),
                     q.ok ? describeQuality(quadMeshQuality(q.pts, q.faces)).c_str() : q.why.c_str(), q.corners.size());
    auto showFit = [&](const char* what, const QuadRemeshResult& x) {
        if (!dbg || !x.ok) return;
        const ShapeFit f = fitOf(x);
        std::fprintf(stderr, "  shape %s: deviation max %.4g (%.3g quad), mean %.3g; hard edges kept %.3f\n", what, f.devMax, f.devMax / ref.quad, f.devMean,
                     f.sharpKept);
    };
    showFit("at size", r);
    showFit("split", q);
    // A layout the global way that came out poor (corners far from square, long quads, triangles left, folds) is made
    // again the local way, and the better of the two kept, unless the other layout came out well (it is kept then).
    // localFallback 2: with neither whole-surface layout sound the point-by-point ones are not made (see the setting).
    auto soundAsItIs = [&](const QuadRemeshResult& x) {
        if (!x.ok) return false;
        const QuadMeshQuality m = quadMeshQuality(x.pts, x.faces);
        return m.closedManifold() && m.triangles + m.others == 0 && folds(x, m) == 0;
    };
    const bool locals = S.localFallback == 1 || (S.localFallback == 2 && (good(r) || good(q) || soundAsItIs(r) || soundAsItIs(q)));
    if (dbg && S.localFallback == 2 && !locals) std::fprintf(stderr, "  neither whole-surface layout is sound: the point-by-point ones are not made on this input\n");
    if (S.localFallback == 2 && !locals && S.globalLayout) r.pointByPointLeftOut = q.pointByPointLeftOut = true;
    if (S.globalLayout && locals && !std::getenv("DNURBS_QUADREMESH_GLOBALONLY")) {
        auto sc = [&](const QuadRemeshResult& x) {
            if (!x.ok) return -1e9;
            const QuadMeshQuality m = quadMeshQuality(x.pts, x.faces);
            return m.valence4Share - 0.01 * m.meanAngleDev - 0.2 * (m.meanAspect - 1) - (m.triangles + m.others > 0 ? 0.3 : 0.0) -
                   (folds(x, m) > 0 ? 0.5 : 0.0);
        };
        // Card 39T3: one that keeps the shape clearly worse (see shapeWorse) is not taken, however tidy.
        auto keepBetter = [&](QuadRemeshResult& x, QuadRemeshResult&& l) {
            if (dbg) std::fprintf(stderr, "  poor global layout (%.3f), local %.3f\n", sc(x), sc(l));
            showFit("local", l);
            if (!l.ok || shapeWorse(l, x)) return;
            if (shapeWorse(x, l) || sc(l) > sc(x)) {
                x = std::move(l);
                std::lock_guard<std::mutex> lock(fitMu);
                fits.erase(&x);
            }
        };
        if (!good(r) && !good(q)) {
            if (!localsMade)
                twoPasses(
                    base, stop,
                    [&](const std::function<bool(double)>& hook) { return timed("point-by-point grid, quads at size", L, [&](double f) { return hook(f) && whole(f); }, false); },
                    [&](const std::function<bool(double)>& prog) { return timed("point-by-point grid, quads twice the size cut in four", L, prog, true); }, lr, lq, {}, dbg,
                    std::max(globalPeak, 1.0), look);
            if (cancelled(lr)) return lr;
            if (stop.load()) return cancelled(lq) ? lq : lr;
            keepBetter(r, std::move(lr));
            keepBetter(q, std::move(lq));
        } else if (r.ok && r.sharpCorners > 0 && std::getenv("DNURBS_QUADREMESH_EXACTLINES")) {
            QuadRemeshResult l = timed("point-by-point grid, quads at size", L, part(0, 1), false);
            if (cancelled(l)) return l;
            keepBetter(r, std::move(l));
        }
    }
    if (!q.ok) return r;
    if (!r.ok) return q;
    auto score = [&](const QuadRemeshResult& x) {
        const QuadMeshQuality m = quadMeshQuality(x.pts, x.faces);
        return m.valence4Share - 0.005 * m.meanAngleDev - 0.1 * (m.meanAspect - 1) - (m.closedManifold() ? 0.0 : 0.5) -
               (folds(x, m) > 0 ? 0.5 : 0.0);
    };
    const bool rQuads = r.triangles + r.others == 0, qQuads = q.triangles + q.others == 0;
    QuadRemeshResult* pick = nullptr;
    // Clearly tidier lines decide; when close, the one that kept clearly more sharp corners (a quarter more), then the
    // tidier.
    const double rs = score(r), qs = score(q);
    const double rc = double(r.corners.size()), qc = double(q.corners.size());
    // Card 39T3: after quads only, one that keeps the shape clearly worse than the other (further from the input than
    // half a quad where the other is not, or a tenth fewer of the hard edges kept) is not chosen.
    // Card 39T3: one folding over itself where the other does not is not chosen even with quads only (machined_part
    // at 2000: once its few triangles were paired off, the split layout with 24 folded edges won on quads only, and the
    // voxel copy it then needed lost the hard edges).
    const int rFold = folds(r, quadMeshQuality(r.pts, r.faces)), qFold = folds(q, quadMeshQuality(q.pts, q.faces));
    if (byShape && (rFold > 0) != (qFold > 0)) pick = rFold > 0 ? &q : &r;
    // Card 39T4: quads only does not decide for one that lost the shape where the other is less than half as far off
    // (a generated chair at 2000: the split layout, quads only, 8.8 quads off the input against 3.4 at size).
    else if (rQuads != qQuads && !(byShape && shapeLost(rQuads ? r : q) && fitOf(rQuads ? q : r).devMax < 0.5 * fitOf(rQuads ? r : q).devMax))
        pick = rQuads ? &r : &q;
    else if (shapeWorse(r, q) != shapeWorse(q, r)) pick = shapeWorse(r, q) ? &q : &r;
    else if (std::abs(rs - qs) > 0.03) pick = rs > qs ? &r : &q;
    else if (std::min(rc, qc) < 0.75 * std::max(rc, qc) && std::max(rc, qc) - std::min(rc, qc) >= 2) pick = rc > qc ? &r : &q;
    else pick = rs >= qs ? &r : &q;
    if (dbg) std::fprintf(stderr, "  kept the layout %s\n", pick == &r ? "at size" : "split");
    return std::move(*pick);
}

// The better layout of `input` (bestLayoutOf), with what it took: "layouts on <on>" and each layout made under it.
QuadRemeshResult bestLayout(const ON_Mesh& input, const QuadRemeshSettings& S, const std::function<bool(double)>& progress, double a, double b,
                            size_t base, const char* on)
{
    std::vector<QuadRemeshResult::Timing> made;
    bool together = false;
    const auto t0 = std::chrono::steady_clock::now();
    QuadRemeshResult r = bestLayoutOf(input, S, progress, a, b, base, made, together);
    r.timings.clear();
    r.timings.push_back({std::string("layouts on ") + on + (together ? ", made at the same time" : ""), secondsSince(t0), {}});
    for (auto& t : made) {
        t.what = "  " + t.what;
        r.timings.push_back(std::move(t));
    }
    return r;
}

// Closed, quads only, and no fold that is the layout's fault. `faults` (when given) gets those folds' count; `ref`: the
// input's shape, made here from `input` when it is needed and not given.
bool sound(const QuadRemeshResult& r, const ON_Mesh& input, const QuadRemeshSettings& S, int* faults = nullptr, const ShapeRef* ref = nullptr)
{
    if (faults) *faults = 0;
    if (!r.ok) return false;
    const QuadMeshQuality m = quadMeshQuality(r.pts, r.faces);
    int bad = 0;
    if (m.foldedEdges > 0) bad = ref ? foldFaults(*ref, r) : foldFaults(shapeRef(input, S), r);
    if (faults) *faults = bad;
    if (std::getenv("DNURBS_QUADREMESH_DEBUG") && m.foldedEdges > 0)
        std::fprintf(stderr, "  %d folded edges, %d of them the layout's fault (the rest where the input turns back itself)\n", m.foldedEdges, bad);
    return m.closedManifold() && bad == 0 && m.triangles + m.others == 0;
}

// Card 39Y: the few faces that keep a result from being a SubD (a generated chair: 1 non-manifold edge, 2 pinched
// points, 2 faces without area among 8500) taken out: faces with a point twice or no area dropped, then a face giving
// an edge a third face (or running it the same way as another) dropped and pinched points split (makeManifold). Only
// when there is such a fault: a sound result is left exactly as it is.
void soundUp(QuadRemeshResult& r)
{
    if (!r.ok) return;
    const QuadMeshQuality q = quadMeshQuality(r.pts, r.faces);
    if (q.nonManifoldEdges == 0 && q.pinchedPoints == 0 && q.degenerateFaces == 0 && q.misorientedEdges == 0) return;
    ON_BoundingBox box;
    for (const auto& p : r.pts) box.Set(p, box.IsValid());
    const double tiny = 1e-12 * std::max(1e-300, box.Diagonal().LengthSquared());
    splitLineTriangles(r.pts, r.faces, r.creases);
    std::vector<std::vector<int>> kept;
    for (const auto& F : r.faces) {
        std::vector<int> s(F);
        std::sort(s.begin(), s.end());
        if (F.size() < 3 || std::adjacent_find(s.begin(), s.end()) != s.end()) continue;
        V3 nw(0, 0, 0);
        for (size_t a = 1; a + 1 < F.size(); ++a) nw += cross(r.pts[size_t(F[a])] - r.pts[size_t(F[0])], r.pts[size_t(F[a + 1])] - r.pts[size_t(F[0])]);
        if (nw.LengthSquared() <= tiny) continue;
        kept.push_back(F);
    }
    r.faces.swap(kept);
    std::vector<P3> pts(r.pts.begin(), r.pts.end());
    std::vector<char> onOpen(pts.size(), 0);
    std::vector<int> source(pts.size(), -1);
    makeManifold(r.faces, pts, onOpen, source);
    r.pts.assign(pts.begin(), pts.end());
    r.quads = r.triangles = r.others = 0;
    for (const auto& f : r.faces) (f.size() == 4 ? r.quads : f.size() == 3 ? r.triangles : r.others)++;
}

}  // namespace

QuadRemeshResult quadRemeshLayouts(const ON_Mesh& input, const QuadRemeshSettings& S0, const std::function<bool(double)>& progress);

QuadSymmetry quadSymmetryOf(const ON_Mesh& m, const QuadRemeshSettings& s)
{
    QuadSymmetry best;
    if (m.m_F.Count() == 0 || (s.densityPaint && m.m_C.Count() == m.m_V.Count())) return best;
    const ON_BoundingBox box = m.BoundingBox();
    const double size = box.Diagonal().Length();
    if (!(size > 0)) return best;
    // What the quads could show: nothing off by more than a third of one, nearly all of it within a twelfth.
    const double quad = std::sqrt(std::max(meshFacesArea(m), 0.0) / std::max(8, s.targetQuads));
    const double most = quad / 3, nearly = quad / 12;
    std::vector<ON_3dPoint> pts;
    const int nv = m.m_V.Count(), nf = m.m_F.Count();
    constexpr int kMost = 20000;
    for (int k = 0; k < nv; k += 1 + nv / kMost) pts.push_back(m.Vertex(k));
    for (int k = 0; k < nf; k += 1 + nf / kMost) {
        const ON_MeshFace& f = m.m_F[k];
        ON_3dPoint c = m.Vertex(f.vi[0]) + ON_3dVector(m.Vertex(f.vi[1])) + ON_3dVector(m.Vertex(f.vi[2]));
        pts.push_back(f.IsTriangle() ? c / 3.0 : (c + ON_3dVector(m.Vertex(f.vi[3]))) / 4.0);
    }
    std::optional<TriangleTree> tree;
    double bestMost = 1e300;
    for (int axis = 0; axis < 3; ++axis) {
        const double middle = 0.5 * (box.m_min[axis] + box.m_max[axis]);
        // The world plane when the object lies evenly about it, else the one through its middle.
        const double at = std::abs(middle) <= 0.5 * most ? 0 : middle;
        if (box.m_max[axis] - box.m_min[axis] < 2 * quad) continue;
        if (!tree) tree.emplace(trianglesOfMeshes({&m}));
        std::vector<double> off;
        off.reserve(pts.size());
        bool even = true;
        for (ON_3dPoint p : pts) {
            p[axis] = 2 * at - p[axis];
            const auto n = tree->nearest(p, 1.01 * most);
            if (n.triangle < 0 || n.point.DistanceTo(p) > most) {
                even = false;
                break;
            }
            off.push_back(n.point.DistanceTo(p));
        }
        if (!even) continue;
        const double worst = *std::max_element(off.begin(), off.end());
        auto at98 = off.begin() + std::ptrdiff_t(0.98 * double(off.size() - 1));
        std::nth_element(off.begin(), at98, off.end());
        if (*at98 > nearly) continue;
        // The guides as even as the mesh.
        for (const auto& g : s.guides) {
            for (size_t k = 0; even && k < g.size(); k += 1 + g.size() / 50) {
                ON_3dPoint p = g[k];
                p[axis] = 2 * at - p[axis];
                even = std::any_of(s.guides.begin(), s.guides.end(), [&](const std::vector<ON_3dPoint>& o) {
                    for (size_t j = 0; j + 1 < o.size(); ++j)
                        if (ON_Line(o[j], o[j + 1]).MinimumDistanceTo(p) <= most) return true;
                    return false;
                });
            }
            if (!even) break;
        }
        if (!even) continue;
        // The evenest; of those about as even (a ball), x before y before z.
        if (best.axis < 0 || *at98 < 0.5 * bestMost - 1e-6 * size) best = {axis, at, worst}, bestMost = *at98;
    }
    return best;
}

QuadRemeshResult quadRemesh(const ON_Mesh& input, const QuadRemeshSettings& S0, const std::function<bool(double)>& progress)
{
    if (S0.symmetry != kQuadSymmetryAuto) return quadRemeshLayouts(input, S0, progress);
    QuadRemeshSettings s = S0;
    const QuadSymmetry even = quadSymmetryOf(input, S0);
    s.symmetry = even.axis + 1;
    if (even.axis < 0) return quadRemeshLayouts(input, s, progress);
    // About the plane through its middle: moved onto the world plane for the work, and back.
    ON_3dVector shift = ON_3dVector::ZeroVector;
    shift[even.axis] = -even.at;
    ON_Mesh moved(input);
    if (even.at != 0) {
        moved.Translate(shift);
        for (auto& g : s.guides)
            for (auto& p : g) p += shift;
    }
    QuadRemeshResult r = quadRemeshLayouts(moved, s, progress);
    if (even.at != 0)
        for (auto& p : r.pts) p -= shift;
    if (r.why == "Cancelled.") return r;
    // The halves did not go together (open along the middle, or faces doubled there): laid out whole, unless that is no
    // sounder. A few folds elsewhere are no reason to: from about 8000 quads most layouts have some, whole ones too, and
    // the second go only took longer than the first (2026-12-22, the user: QuadRemesh hung).
    bool apart = !r.ok;
    if (r.ok) {
        const QuadMeshQuality m = quadMeshQuality(r.pts, r.faces);
        apart = (m.openEdges > 0 || m.nonManifoldEdges > 0 || m.misorientedEdges > 0) && quadMeshQuality(input).openEdges == 0;
    }
    if (apart) {
        s = S0;
        s.symmetry = 0;
        QuadRemeshResult whole = quadRemeshLayouts(input, s, progress);
        if (whole.why == "Cancelled.") return whole;
        if (!r.ok || sound(whole, input, s)) return whole;
    }
    r.note += std::string(r.note.empty() ? "" : " ") + "Even on both sides of " + "XYZ"[even.axis] + " (Symmetry=Auto).";
    return r;
}

// The layouts made and the better kept (and the voxel copy's when the mesh folds through itself).
QuadRemeshResult quadRemeshLayouts(const ON_Mesh& input, const QuadRemeshSettings& S0, const std::function<bool(double)>& progress)
{
    // The user, 2026-11-18: painted density is laid out the local way (a seamless grid can only stretch its quads; the
    // local way puts in the poles a change of size needs).
    QuadRemeshSettings S = S0;
    if (S.densityPaint) S.globalLayout = false;
    // The user, 2026-11-17: quads only, sound and tidy. Two layouts, the better kept: quads at their size with the
    // triangles left paired off (the straightest lines along hard edges), and quads twice the size each cut in four
    // (rounder shapes come out with fewer poles). Quads only first, then tidier lines, then the one that kept more sharp
    // corners.
    ON_Mesh in(input);
    in.DestroyTopology();
    const double size = in.BoundingBox().Diagonal().Length();
    if (size > 0) weldMesh(in, 180, 1e-9 * size);
    in.DestroyTopology();
    const QuadMeshQuality inQ = quadMeshQuality(in);
    const bool closed = in.m_F.Count() > 0 && inQ.openEdges == 0;
    const size_t base = residentBytes();
    const auto began = std::chrono::steady_clock::now();
    // 2026-12-24 (the user: 174,574 faces to 20,000 quads within 60 s): the voxel copy, from which a closed input whose
    // layout came out unsound is laid out again, was made after the input's layouts were done (17 s there). An input
    // that lies folded over itself somewhere is the kind that needs the copy, so for such an input it is made beside
    // the input's layouts, on a thread of its own, and is ready when they are; it is thrown away when the input's
    // layout is sound after all. The same copy either way. Only where the four layouts fit in memory side by side.
    // DNURBS_QUADREMESH_COPYAFTER: made after, as before (to compare times). DNURBS_QUADREMESH_COPYBESIDE: beside
    // also for an input with no folded edge (to test that a copy not needed is stopped at once).
    const double area = meshFacesArea(in);
    VoxelRemeshSettings vs;
    vs.voxelSize = std::sqrt(area / std::max(8, S.targetQuads)) / 3;
    vs.smooth = 1;
    VoxelRemeshResult v;
    double copySeconds = 0;
    std::atomic<bool> stopCopy{false}, copyDone{false};
    // 2026-12-24, next: the copy was ready at 33 s on that bust and then waited till the input's layouts ended at 56 s,
    // three of the four cores idle from 35 s on (only the point-by-point layout at size still going). The copy's
    // layouts are now begun on the copy's thread beside what is left of the input's; they are stopped when the
    // input's layout is sound after all. Memory: only where the copy's four fit side by side by the count, and what
    // the process has grown by so far plus half that count fits too. Half, because two sets do not need their most
    // at the same moment (a layout needs its most while its grid is solved): the bust's two whole-surface layouts
    // with the copy's four beside them were counted at 5.9 GB and the process grew by 3.5 GB at most. That is a
    // rule of thumb, so while both are going the growth is watched: past what layouts may take, the copy's are
    // stopped and made after, as before. Where it does not fit when the copy is ready (that bust: grown by 3.0 to
    // 3.2 GB with the input's four going, the copy's counted at 3.6 GB, 4 GB allowed) it is asked again every
    // 0.2 s, now with a tenth of the allowance kept free: the input's whole-surface layouts end well before its
    // point-by-point ones (35 s against 54 s there) and give their memory back. The same layouts, so the same
    // result.
    // DNURBS_QUADREMESH_LAYOUTSAFTER: never begun beside (to compare times).
    QuadRemeshResult early;
    std::atomic<bool> earlyBegun{false}, inputDone{false}, threadDone{false}, overMemory{false};
    std::atomic<double> earlyAt{0};
    double earlyWaited = 0;  // seconds the copy's layouts waited for memory before they were begun beside the input's
    std::thread copyThread;
    struct Joined {
        std::atomic<bool>& stop;
        std::thread& thread;
        ~Joined()
        {
            stop = true;
            if (thread.joinable()) thread.join();
        }
    } joined{stopCopy, copyThread};
    const double sideBySide = S.globalLayout ? fourLayoutsBytes(in, S) : 0;
    const bool ahead = closed && (inQ.foldedEdges > 0 || std::getenv("DNURBS_QUADREMESH_COPYBESIDE")) && sideBySide > 0 && sideBySide <= double(layoutsAtOnceBytes()) && std::thread::hardware_concurrency() >= 4 &&
                       !std::getenv("DNURBS_QUADREMESH_GLOBALONLY") && !std::getenv("DNURBS_QUADREMESH_SEQUENTIAL") && !std::getenv("DNURBS_QUADREMESH_COPYAFTER");
    const size_t mayTake = layoutsAtOnceBytes();
    if (ahead)
        copyThread = std::thread([&] {
            const auto from = std::chrono::steady_clock::now();
            v = voxelRemesh({&in}, vs, [&](double) { return !stopCopy.load(); });
            copySeconds = secondsSince(from);
            copyDone = true;
            if (v.ok && !stopCopy.load() && !inputDone.load() && !std::getenv("DNURBS_QUADREMESH_LAYOUTSAFTER") && !std::getenv("DNURBS_QUADREMESH_EXACTLINES")) {
                const double need = fourLayoutsBytes(v.mesh, S);
                const bool dbgCopy = std::getenv("DNURBS_QUADREMESH_DEBUG") != nullptr;
                const auto asked = std::chrono::steady_clock::now();
                bool fits = false, said = false;
                while (need > 0 && need <= double(mayTake) && !stopCopy.load() && !inputDone.load()) {
                    const size_t now = residentBytes();
                    const double grown = now > base ? double(now - base) : 0;
                    // Asked again later, a tenth of the allowance is kept free: the process was at a low then (layouts
                    // just ended) and what is left of the input's can still grow.
                    fits = grown + need / 2 <= (said ? 0.9 : 1.0) * double(mayTake);
                    if (dbgCopy && (fits || !said))
                        std::fprintf(stderr, "  the voxel copy is there after %.1f s, the input's layouts still going: its layouts %s (grown by %.0f MB so far, its four counted at %.0f MB, layouts may take %zu MB)\n",
                                     copySeconds, fits ? (said ? "begun beside them now" : "begun beside them") : "wait for memory", grown / 1048576, need / 1048576, mayTake >> 20);
                    said = true;
                    if (fits) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(200));
                }
                if (fits && !stopCopy.load() && !inputDone.load()) {
                    earlyWaited = secondsSince(asked);
                    earlyBegun = true;
                    early = bestLayout(v.mesh, S, [&](double f) {
                        earlyAt = f;
                        return !stopCopy.load();
                    }, 0, 1, base, "the voxel copy");
                }
            }
            threadDone = true;
        });
    // While the copy's layouts go beside the input's: what the process has grown by is watched (see above).
    size_t mostTogether = 0;  // the most the process had grown by while both were going (for the debug line)
    const std::function<bool(double)> watched = [&](double f) {
        if (earlyBegun.load() && !threadDone.load() && !overMemory.load()) {
            const size_t now = residentBytes();
            if (now > base) mostTogether = std::max(mostTogether, now - base);
            if (now > base && now - base > mayTake) overMemory = true, stopCopy = true;
        }
        return !progress || progress(f);
    };
    if (S.phase) S.phase(ahead ? "layouts on the input, a voxel copy of it beside them" : "layouts on the input");
    // 2026-12-24 an experiment, 2026-12-26 the way it is done (the user's go-ahead of 2026-12-25; record:
    // quadremesh_speed.md, sections 8 and 9; DNURBS_QUADREMESH_INPUTWHOLEFIRST=0: as before): on an input folded over
    // itself (the kind the voxel copy is for, and the copy is on its way), with no hard edges to keep, the
    // point-by-point layouts are not made on the input when both whole-surface layouts came out unsound: the input is
    // laid out again from the copy anyway, where all four are made. Less work (83 of that bust's 270 thread-seconds).
    // Where the input's own layout turns out to be the one handed back after all, and it is not a poor one, the
    // point-by-point layouts are made then and the choice made as it always was (below).
    QuadRemeshSettings onInput = S;
    const char* wholeFirst = std::getenv("DNURBS_QUADREMESH_INPUTWHOLEFIRST");
    if (ahead && !S.detectHardEdges && S.localFallback == 1 && !(wholeFirst && std::string(wholeFirst) == "0")) onInput.localFallback = 2;
    QuadRemeshResult r = bestLayout(in, onInput, ahead ? watched : progress, 0, closed ? 0.6 : 1, base, "the input");
    inputDone = true;
    // 2026-12-23: what every step took, on whichever result goes back.
    std::vector<QuadRemeshResult::Timing> spent = r.timings;
    // And how that result stands (QuadRemeshResult::Standing): far fewer quads than asked, many edges folded with a
    // face the wrong way round, or far from the input, and it is said to be poor, with what the input has to do with it.
    auto judged = [&](QuadRemeshResult& x) {
        if (!x.ok || x.faces.empty() || in.m_F.Count() == 0) return;
        if (x.standing.foldFaults >= 0) return;  // judged already
        const auto from = std::chrono::steady_clock::now();
        const ShapeRef ref = shapeRef(in, S);
        const ShapeFit fit = shapeFit(ref, x);
        auto& st = x.standing;
        st.asked = S.targetQuads;
        st.quad = ref.quad;
        st.devMean = fit.devMean;
        st.devMax = fit.devMax;
        st.foldFaults = foldFaults(ref, x);
        st.inputFolded = inQ.foldedEdges;
        st.inputEdges = (3 * inQ.triangles + 4 * inQ.quads) / 2;
        const int faces = int(x.faces.size());
        auto num = [](double v) {
            char b[32];
            std::snprintf(b, sizeof b, "%.3g", v);
            return std::string(b);
        };
        std::string what;
        auto add = [&](const std::string& t) { what += (what.empty() ? "" : "; ") + t; };
        if (st.asked >= 200 && faces < st.asked / 2) add(std::to_string(faces) + " faces where about " + std::to_string(st.asked) + " quads were asked");
        if (st.foldFaults > std::max(10, faces / 100))
            add(std::to_string(st.foldFaults) + " of its edges are folded with a face the wrong way round on the input");
        if (st.quad > 0 && st.devMean > 0.25 * st.quad)
            add("it lies " + num(st.devMean) + " from the input on average, " + num(st.devMean / st.quad) + " of a quad's edge (" + num(st.quad) + ")");
        if (!what.empty()) {
            const bool inputFolds = st.inputFolded > std::max(20, st.inputEdges / 200);
            x.poor = "Poor result, kept only to be looked at (do not build on it): " + what + "." +
                     (inputFolds ? " The input lies folded over itself along " + std::to_string(st.inputFolded) + " of its " + std::to_string(st.inputEdges) +
                                       " edges (faces lying back on their neighbours, as a mesh pulled onto another from far away is left), and the layout takes "
                                       "those folds for thin parts: make it of even faces first (Sculpt's Remesh, VoxelRemesh, or ProjectToTarget again with "
                                       "Remesh=Yes), then QuadRemesh."
                                 : " VoxelRemesh or Sculpt's Remesh on the input first, or a higher TargetQuadCount, may do better.");
        }
        if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
            std::fprintf(stderr, "  standing: %d faces of %d asked, %d fold faults, deviation mean %.4g max %.4g (quad %.4g); the input: %d folded of %d edges; %.2f s%s\n",
                         faces, st.asked, st.foldFaults, st.devMean, st.devMax, st.quad, st.inputFolded, st.inputEdges, secondsSince(from),
                         x.poor.empty() ? "" : "; POOR");
    };
    auto timedOut = [&](QuadRemeshResult x) {
        judged(x);
        spent.push_back({"all", secondsSince(began), {}});
        x.timings = spent;
        return x;
    };
    int rFaults = 0;
    if (!r.ok || !closed || sound(r, in, S, &rFaults) || std::getenv("DNURBS_QUADREMESH_GLOBALONLY")) {
        if (ahead) {
            // The copy is not needed: stopped where it is.
            const auto from = std::chrono::steady_clock::now();
            const bool was = copyDone.load(), laying = earlyBegun.load() && !threadDone.load();
            stopCopy = true;
            copyThread.join();
            if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                std::fprintf(stderr, "  the voxel copy made beside the input's layouts is not needed: %s, %.2f s to stop\n",
                             laying ? "its layouts were going" : was ? "it was ready" : "stopped", secondsSince(from));
        }
        if (r.ok && progress) progress(1);
        return timedOut(std::move(r));
    }
    // A closed mesh that still came out unsound folds through itself or is thinner than a quad somewhere (a hard
    // sculpt): remeshed from a voxel copy of it (VoxelRemesh, voxels a third of a quad), which is one clean closed
    // surface, the way one would by hand.
    const auto voxelFrom = std::chrono::steady_clock::now();
    const char* onCopy = "layouts on the voxel copy (the input's own came out unsound)";
    bool saidOnCopy = false;
    if (ahead) {
        // Made beside the input's layouts: usually ready by now, and its own layouts on their way.
        if (S.phase && !copyDone.load()) S.phase("voxel copy of the input");
        while (!threadDone.load()) {
            const bool laying = earlyBegun.load();
            if (laying && !saidOnCopy) {
                saidOnCopy = true;
                if (S.phase) S.phase(onCopy);
            }
            if (progress && !progress(laying ? 0.7 + 0.3 * earlyAt.load() : 0.65)) stopCopy = true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        copyThread.join();
        spent.push_back({"voxel copy of the input (" + std::to_string(v.ok ? v.mesh.m_F.Count() : 0) + " faces), made beside the input's layouts", copySeconds, {}});
        if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
            std::fprintf(stderr, "  the voxel copy was made beside the input's layouts (%.1f s)%s; waited %.1f s more\n", copySeconds,
                         overMemory.load() ? ", its layouts begun beside them and stopped (too much memory together)" : earlyBegun.load() ? ", its layouts begun beside them" : "",
                         secondsSince(voxelFrom));
        if (std::getenv("DNURBS_QUADREMESH_DEBUG") && earlyBegun.load())
            std::fprintf(stderr, "  the copy's layouts waited %.1f s for memory before they were begun; with the input's still going the process grew by %zu MB at most (layouts may take %zu MB)\n",
                         earlyWaited, mostTogether >> 20, mayTake >> 20);
    } else {
        if (S.phase) S.phase("voxel copy of the input");
        v = voxelRemesh({&in}, vs, progress ? [&progress](double f) { return progress(0.6 + 0.1 * f); } : std::function<bool(double)>());
        spent.push_back({"voxel copy of the input (" + std::to_string(v.ok ? v.mesh.m_F.Count() : 0) + " faces)", secondsSince(voxelFrom), {}});
    }
    QuadRemeshResult q;
    if (v.ok) {
        if (earlyBegun.load() && !(!early.ok && early.why == "Cancelled.")) {
            q = std::move(early);
            if (!q.timings.empty()) q.timings.front().what += ", begun beside the input's layouts";
        } else {
            if (S.phase && !saidOnCopy) S.phase(onCopy);
            q = bestLayout(v.mesh, S, progress, 0.7, 1, base, "the voxel copy");
        }
        spent.insert(spent.end(), q.timings.begin(), q.timings.end());
    }
    // The voxel copy's layout is measured against the input too (its folds, its shape).
    int qFaults = 0;
    const bool qSound = q.ok && sound(q, in, S, &qFaults);
    // Which of the two goes back: the input's own layout `first` (with its faults), or the voxel copy's (`clean`: as a
    // sound layout of one clean closed surface).
    auto chosen = [&](QuadRemeshResult& first, int firstFaults, bool& clean) -> QuadRemeshResult* {
        clean = false;
        if (!q.ok) return &first;
        if (!qSound) {
            bool copys = qFaults < firstFaults;
            // 2026-12-24: with as many faults as the first, the voxel copy's is still the better when it has fewer poles
            // and is no further from the input at its worst place (the bust of 174,574 faces: 328 poles against 649, 1.3
            // quads off against 2.9). Before the grid was solved directly the first had more faults there, so this was
            // the layout kept anyway.
            if (qFaults == firstFaults && !std::getenv("DNURBS_QUADREMESH_GLOBALONLY")) {
                const ShapeRef ref = shapeRef(in, S);
                const ShapeFit fr = shapeFit(ref, first), fq = shapeFit(ref, q);
                const QuadMeshQuality mr = quadMeshQuality(first.pts, first.faces), mq = quadMeshQuality(q.pts, q.faces);
                copys = mq.poles < mr.poles && fq.devMax <= fr.devMax && mq.closedManifold() >= mr.closedManifold() &&
                        mq.triangles + mq.others <= mr.triangles + mr.others;
                if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                    std::fprintf(stderr, "  as many faults (%d): the voxel copy's %d poles, deviation max %.4g, the first's %d, %.4g: %s\n", qFaults, mq.poles, fq.devMax,
                                 mr.poles, fr.devMax, copys ? "the voxel copy's kept" : "the first kept");
            }
            return copys ? &q : &first;
        }
        // Card 39T4: the voxel copy's layout, sound but clearly further from the input than the first (thin bars lost in
        // the voxels), is not taken: the first, with its folds, keeps the shape (it still makes a SubD).
        if (const char* e = std::getenv("DNURBS_QUADREMESH_SHAPEPICK"); !(e && std::string(e) == "0")) {
            const ShapeRef ref = shapeRef(in, S);
            const ShapeFit fr = shapeFit(ref, first), fq = shapeFit(ref, q);
            if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                std::fprintf(stderr, "  voxel copy's layout: deviation max %.4g against the first's %.4g\n", fq.devMax, fr.devMax);
            if (fq.devMax > 0.5 * ref.quad && fq.devMax > 1.5 * fr.devMax) return &first;
        }
        clean = true;
        return &q;
    };
    bool clean = false;
    QuadRemeshResult* kept = chosen(r, rFaults, clean);
    // 2026-12-26: the input's own layout is the one to hand back, and the point-by-point layouts were left out on the
    // input (above), so it was never compared with them. Unless it is a poor one anyway (they are not made to change one
    // poor result for another: measured, 35 to 60 s more on a bust for that), the input is laid out again with them, and
    // the choice made as it always was: a sound one goes back as it is, else it stands against the copy's again.
    const bool copyStopped = !q.ok && q.why == "Cancelled.";  // (the user's Cancel: nothing more is begun)
    if (kept == &r && r.pointByPointLeftOut && !copyStopped) {
        judged(r);
        // (DNURBS_QUADREMESH_AGAINALWAYS: for a poor one too, to check that what comes of it is what the way before gave.)
        if (r.poor.empty() || std::getenv("DNURBS_QUADREMESH_AGAINALWAYS")) {
            if (std::getenv("DNURBS_QUADREMESH_DEBUG"))
                std::fprintf(stderr, "  the input's own layout is the one kept, and it was made without the point-by-point ones: the input is laid out again with them\n");
            if (S.phase) S.phase("layouts on the input again, the point-by-point ones with them");
            QuadRemeshResult again = bestLayout(in, S, progress, 0.7, 1, base, "the input, again");
            spent.insert(spent.end(), again.timings.begin(), again.timings.end());
            if (!again.ok && again.why == "Cancelled.") return timedOut(std::move(again));
            if (again.ok) {
                int faults = 0;
                if (sound(again, in, S, &faults)) {
                    if (progress) progress(1);
                    return timedOut(std::move(again));
                }
                r = std::move(again);
                rFaults = faults;
                kept = chosen(r, rFaults, clean);
            }
        }
    }
    if (progress) progress(1);
    if (kept == &q && clean)
        q.note = "The mesh folds through itself; it was remeshed from a voxel copy of it (as VoxelRemesh), so the result is one clean closed surface.";
    return timedOut(std::move(*kept));
}

std::string quadRemeshTimeLine(const QuadRemeshResult& r)
{
    if (r.timings.empty()) return {};
    auto secs = [](double x) {
        char b[32];
        std::snprintf(b, sizeof b, x >= 10 ? "%.0f s" : "%.1f s", x);
        return std::string(b);
    };
    std::string out, group;
    bool inGroup = false;
    double all = 0;
    for (const auto& t : r.timings) {
        if (t.what == "all") {
            all += t.seconds;
            continue;
        }
        const bool layout = t.what.rfind("  ", 0) == 0;
        if (!layout) {
            if (inGroup) out += ")";
            inGroup = false;
            out += (out.empty() ? "" : "; ") + t.what + " " + secs(t.seconds);
            continue;
        }
        out += std::string(inGroup ? "; " : " (") + t.what.substr(2) + " " + secs(t.seconds);
        inGroup = true;
        // The stages that count: a tenth of the layout or more, the longest first, three at most.
        std::vector<std::pair<std::string, double>> st(t.stages);
        std::sort(st.begin(), st.end(), [](const auto& x, const auto& y) { return x.second > y.second; });
        std::string parts;
        for (size_t i = 0; i < st.size() && i < 3; ++i)
            if (st[i].second >= 0.1 * t.seconds && st[i].second >= 0.05) parts += (parts.empty() ? "" : ", ") + st[i].first + " " + secs(st[i].second);
        if (!parts.empty()) out += ": " + parts;
    }
    if (inGroup) out += ")";
    return "Time " + secs(all) + ": " + out + ".";
}

ON_Mesh quadRemeshMesh(const QuadRemeshResult& r)
{
    ON_Mesh m(int(r.faces.size()), int(r.pts.size()), true, false);
    for (size_t i = 0; i < r.pts.size(); ++i) m.SetVertex(int(i), r.pts[i]);
    int f = 0;
    for (const auto& F : r.faces) {
        if (F.size() == 3) m.SetTriangle(f++, F[0], F[1], F[2]);
        else if (F.size() == 4) m.SetQuad(f++, F[0], F[1], F[2], F[3]);
    }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

std::unique_ptr<ON_SubD> quadRemeshSubD(const QuadRemeshResult& r0, std::string* why)
{
    // Card 39Y: a result with a few faults (an edge with three faces, a pinched point, a face without area) is cleaned
    // for the SubD only; the result itself (and Output=Mesh) stays as laid out.
    QuadRemeshResult r = r0;
    soundUp(r);
    SubDNet net;
    net.pts = r.pts;
    net.faces = r.faces;
    net.creases = r.creases;
    net.corners = r.corners;
    return subdOfNet(net, nullptr, why);
}

ON_Mesh meshForRemesh(const ON_Geometry& g)
{
    if (const auto* m = ON_Mesh::Cast(&g)) return *m;
    if (const auto* s = ON_SubD::Cast(&g)) return subdSurfaceMesh(*s);
    std::unique_ptr<ON_Brep> owned;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b) {
        if (const auto* e = ON_Extrusion::Cast(&g)) owned.reset(e->BrepForm());
        else if (const auto* s = ON_Surface::Cast(&g)) owned.reset(s->BrepForm());
        b = owned.get();
    }
    if (!b) return ON_Mesh();
    return closedMesh(*b, meshQuality(*b, 2));
}

QuadMeshQuality quadMeshQuality(const std::vector<ON_3dPoint>& pts, const std::vector<std::vector<int>>& faces)
{
    QuadMeshQuality q;
    q.points = int(pts.size());
    q.faces = int(faces.size());
    std::map<std::pair<int, int>, std::vector<std::pair<int, bool>>> edges;  // (small, large) -> faces, running small->large
    std::vector<V3> fn(faces.size(), V3(0, 0, 0));
    double sumA = 0, sumD = 0;
    int nq = 0, nc = 0;
    for (size_t f = 0; f < faces.size(); ++f) {
        const auto& F = faces[f];
        (F.size() == 4 ? q.quads : F.size() == 3 ? q.triangles : q.others)++;
        std::vector<int> s(F);
        std::sort(s.begin(), s.end());
        V3 nw(0, 0, 0);
        for (size_t a = 0; a < F.size(); ++a) {
            const P3& p = pts[size_t(F[a])];
            const P3& r = pts[size_t(F[(a + 1) % F.size()])];
            nw += V3((p.y - r.y) * (p.z + r.z), (p.z - r.z) * (p.x + r.x), (p.x - r.x) * (p.y + r.y));
        }
        double perim = 0;
        for (size_t a = 0; a < F.size(); ++a) perim += pts[size_t(F[a])].DistanceTo(pts[size_t(F[(a + 1) % F.size()])]);
        const bool degenerate = F.size() < 3 || std::adjacent_find(s.begin(), s.end()) != s.end() ||
                                nw.Length() * 0.5 <= 1e-6 * perim * perim;
        if (degenerate) ++q.degenerateFaces;
        fn[f] = unit(nw);
        for (size_t a = 0; a < F.size(); ++a) {
            const int x = F[a], y = F[(a + 1) % F.size()];
            edges[{std::min(x, y), std::max(x, y)}].push_back({int(f), x < y});
        }
        if (F.size() == 4 && !degenerate) {
            double l[4];
            for (int a = 0; a < 4; ++a) l[a] = pts[size_t(F[size_t(a)])].DistanceTo(pts[size_t(F[size_t((a + 1) % 4)])]);
            const double u = 0.5 * (l[0] + l[2]), v = 0.5 * (l[1] + l[3]);
            const double asp = std::max(u, v) / std::max(std::min(u, v), 1e-300);
            sumA += asp;
            q.maxAspect = std::max(q.maxAspect, asp);
            ++nq;
            for (int a = 0; a < 4; ++a) {
                const P3& c = pts[size_t(F[size_t(a)])];
                const V3 e0 = unit(pts[size_t(F[size_t((a + 1) % 4)])] - c), e1 = unit(pts[size_t(F[size_t((a + 3) % 4)])] - c);
                const double ang = std::acos(std::clamp(dot(e0, e1), -1.0, 1.0)) * 180 / ON_PI;
                const double d = std::abs(ang - 90);
                sumD += d;
                q.maxAngleDev = std::max(q.maxAngleDev, d);
                ++nc;
            }
        }
    }
    std::vector<int> valence(pts.size(), 0);
    std::vector<char> open(pts.size(), 0), used(pts.size(), 0);
    for (const auto& [e, fs] : edges) {
        ++valence[size_t(e.first)];
        ++valence[size_t(e.second)];
        used[size_t(e.first)] = used[size_t(e.second)] = 1;
        if (fs.size() == 1) {
            ++q.openEdges;
            open[size_t(e.first)] = open[size_t(e.second)] = 1;
        } else if (fs.size() > 2) {
            ++q.nonManifoldEdges;
        } else {
            if (fs[0].second == fs[1].second) ++q.misorientedEdges;
            if (dot(fn[size_t(fs[0].first)], fn[size_t(fs[1].first)]) < -0.5) ++q.foldedEdges;
        }
    }
    // Pinched points: the faces round a point that are not one fan (two fans meeting at the point).
    {
        std::unordered_map<std::uint64_t, int> half;
        std::vector<std::vector<int>> vfs(pts.size());
        for (size_t f = 0; f < faces.size(); ++f)
            for (size_t a = 0; a < faces[f].size(); ++a) {
                half[(std::uint64_t(unsigned(faces[f][a])) << 32) | unsigned(faces[f][(a + 1) % faces[f].size()])] = int(f);
                vfs[size_t(faces[f][a])].push_back(int(f));
            }
        for (size_t i = 0; i < pts.size(); ++i) {
            if (vfs[i].size() < 2 || open[i]) continue;
            // Walk round from the first face: next face across the edge coming into i.
            int f = vfs[i][0], seen = 0;
            do {
                const auto& F = faces[size_t(f)];
                const size_t a = size_t(std::find(F.begin(), F.end(), int(i)) - F.begin());
                if (a >= F.size()) break;
                const int prev = F[(a + F.size() - 1) % F.size()];
                auto it = half.find((std::uint64_t(i) << 32) | unsigned(prev));
                if (it == half.end()) break;
                f = it->second;
                ++seen;
            } while (f != vfs[i][0] && seen <= int(vfs[i].size()));
            if (seen != int(vfs[i].size())) ++q.pinchedPoints;
        }
    }
    for (size_t i = 0; i < pts.size(); ++i) {
        if (!used[i] || open[i]) continue;
        ++q.interiorPoints;
        (valence[i] == 4 ? q.valence4 : q.poles)++;
    }
    q.valence4Share = q.interiorPoints ? double(q.valence4) / q.interiorPoints : 0;
    q.meanAspect = nq ? sumA / nq : 0;
    q.meanAngleDev = nc ? sumD / nc : 0;
    // ---- the user, 2026-11-18: loop straightness. Around each regular inner point (four edges, all faces quads) the
    // neighbours in order; the loop through it pairs opposite ones.
    {
        std::vector<std::vector<int>> ring(pts.size());  // neighbours in order round the point (inner points only)
        std::vector<V3> vn(pts.size(), V3(0, 0, 0));
        std::unordered_map<std::uint64_t, int> half;
        std::vector<std::vector<int>> vfs(pts.size());
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& F = faces[f];
            for (size_t a = 0; a < F.size(); ++a) {
                half[(std::uint64_t(unsigned(F[a])) << 32) | unsigned(F[(a + 1) % F.size()])] = int(f);
                vfs[size_t(F[a])].push_back(int(f));
                vn[size_t(F[a])] += fn[f];
            }
        }
        std::vector<char> regular(pts.size(), 0);
        for (size_t i = 0; i < pts.size(); ++i) {
            if (!used[i] || open[i] || valence[i] != 4 || vfs[i].size() != 4) continue;
            bool quads = true;
            for (int f : vfs[i]) quads = quads && faces[size_t(f)].size() == 4;
            if (!quads) continue;
            // Walk round: in face f, the point after i is a neighbour; the next face is across the edge (i, prev).
            std::vector<int> nbs;
            int f = vfs[i][0];
            for (int k = 0; k < 4; ++k) {
                const auto& F = faces[size_t(f)];
                const size_t a = size_t(std::find(F.begin(), F.end(), int(i)) - F.begin());
                if (a >= F.size()) break;
                nbs.push_back(F[(a + 1) % F.size()]);
                const int prev = F[(a + F.size() - 1) % F.size()];
                auto it = half.find((std::uint64_t(i) << 32) | unsigned(prev));
                if (it == half.end()) break;
                f = it->second;
            }
            if (nbs.size() != 4 || f != vfs[i][0]) continue;
            ring[i] = nbs;
            regular[i] = 1;
        }
        double turn = 0;
        int turns = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            if (!regular[i]) continue;
            const V3 n = unit(vn[i]);
            for (int k = 0; k < 2; ++k) {
                V3 a = pts[i] - pts[size_t(ring[i][size_t(k)])], b = pts[size_t(ring[i][size_t(k + 2)])] - pts[i];
                a = unit(a - n * dot(n, a)), b = unit(b - n * dot(n, b));
                if (a.Length() == 0 || b.Length() == 0) continue;
                turn += std::acos(std::clamp(dot(a, b), -1.0, 1.0)) * 180 / ON_PI;
                ++turns;
            }
        }
        q.meanTurn = turns ? turn / turns : 0;
        // Loops: from each edge not yet walked, both ways on through regular points.
        std::set<std::pair<int, int>> walked;
        long loopEdges = 0, loopsCount = 0;
        auto ekey = [](int x, int y) { return std::make_pair(std::min(x, y), std::max(x, y)); };
        for (const auto& [e, fs] : edges) {
            if (walked.count(e)) continue;
            walked.insert(e);
            long len = 1;
            for (int dir = 0; dir < 2; ++dir) {
                int from = dir ? e.second : e.first, at = dir ? e.first : e.second;
                for (size_t guard = 0; guard < edges.size(); ++guard) {
                    if (!regular[size_t(at)]) break;
                    const auto& r = ring[size_t(at)];
                    const size_t k = size_t(std::find(r.begin(), r.end(), from) - r.begin());
                    if (k >= 4) break;
                    const int next = r[(k + 2) % 4];
                    if (!walked.insert(ekey(at, next)).second) break;
                    ++len;
                    from = at;
                    at = next;
                }
            }
            loopEdges += len;
            ++loopsCount;
        }
        q.meanLoopEdges = loopsCount ? double(loopEdges) / double(loopsCount) : 0;
    }
    return q;
}

QuadMeshQuality quadMeshQuality(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> pts;
    for (int i = 0; i < m.m_V.Count(); ++i) pts.push_back(m.Vertex(i));
    std::vector<std::vector<int>> faces;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        if (F.IsQuad()) faces.push_back({F.vi[0], F.vi[1], F.vi[2], F.vi[3]});
        else faces.push_back({F.vi[0], F.vi[1], F.vi[2]});
    }
    return quadMeshQuality(pts, faces);
}

QuadMeshQuality quadMeshQuality(const ON_SubD& s)
{
    const SubDNet net = subdNet(s);
    return quadMeshQuality(net.pts, net.faces);
}

std::string describeQuality(const QuadMeshQuality& q)
{
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  "%d faces (%d quads, %d tris, %d other); open %d, non-manifold %d, pinched %d, misoriented %d, degenerate %d, folded %d; "
                  "valence-4 %.1f %% (%d poles of %d inner points); aspect mean %.2f max %.2f; angle dev mean %.1f max %.1f deg; "
                  "loops turn %.2f deg, %.1f edges",
                  q.faces, q.quads, q.triangles, q.others, q.openEdges, q.nonManifoldEdges, q.pinchedPoints, q.misorientedEdges, q.degenerateFaces,
                  q.foldedEdges, 100 * q.valence4Share, q.poles, q.interiorPoints, q.meanAspect, q.maxAspect, q.meanAngleDev,
                  q.maxAngleDev, q.meanTurn, q.meanLoopEdges);
    return buf;
}

}  // namespace dn
