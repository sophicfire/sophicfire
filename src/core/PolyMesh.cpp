// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// The polygon mesh of the Mesh nodes (PolyMesh.h; docs/commands/mesh_nodes.md).
#include "core/PolyMesh.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <numeric>
#include <set>
#include <sstream>
#include <unordered_map>

#include "core/MeshOffset.h"

namespace dn {

namespace {

// Card 39R3: the share of its room a point may move each level (DNURBS_SUBD_HOLD: 0 turns card 39R3's changes
// to creased subdivision off, for comparing).
double holdShare()
{
    static const double s = [] {
        const char* e = std::getenv("DNURBS_SUBD_HOLD");
        return e ? std::atof(e) : 0.25;
    }();
    return s;
}

ON_3dPoint mid(const ON_3dPoint& a, const ON_3dPoint& b) { return ON_3dPoint((a.x + b.x) / 2, (a.y + b.y) / 2, (a.z + b.z) / 2); }

ON_3dVector newell(const std::vector<ON_3dPoint>& p)
{
    ON_3dVector n(0, 0, 0);
    const size_t c = p.size();
    for (size_t i = 0; i < c; ++i) {
        const ON_3dPoint& a = p[i];
        const ON_3dPoint& b = p[(i + 1) % c];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

std::vector<ON_3dPoint> cornersOf(const PolyMesh& pm, const std::vector<int>& face)
{
    std::vector<ON_3dPoint> p;
    p.reserve(face.size());
    for (int i : face) p.push_back(pm.v[size_t(i)]);
    return p;
}

// A face cut into triangles (indices into the face's own corners): a quad along its shorter diagonal, a larger face by
// cutting off ears in its own plane (a fan when that fails).
std::vector<std::array<int, 3>> faceTriangles(const std::vector<ON_3dPoint>& p)
{
    const int n = int(p.size());
    std::vector<std::array<int, 3>> t;
    if (n < 3) return t;
    if (n == 3) return {{0, 1, 2}};
    if (n == 4) {
        if (p[0].DistanceTo(p[2]) <= p[1].DistanceTo(p[3])) return {{0, 1, 2}, {0, 2, 3}};
        return {{0, 1, 3}, {1, 2, 3}};
    }
    ON_3dVector nz = newell(p);
    if (!nz.Unitize()) {
        for (int i = 1; i + 1 < n; ++i) t.push_back({0, i, i + 1});
        return t;
    }
    ON_3dVector nx = p[1] - p[0];
    nx = nx - (nx * nz) * nz;
    if (!nx.Unitize()) {
        nx.PerpendicularTo(nz);
        nx.Unitize();
    }
    const ON_3dVector ny = ON_CrossProduct(nz, nx);
    std::vector<ON_2dPoint> q(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) q[size_t(i)] = ON_2dPoint((p[size_t(i)] - p[0]) * nx, (p[size_t(i)] - p[0]) * ny);
    auto cross = [](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c) {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    };
    std::vector<int> ring(static_cast<size_t>(n));
    std::iota(ring.begin(), ring.end(), 0);
    int guard = 0;
    while (ring.size() > 3 && guard++ < n * n) {
        bool cut = false;
        const size_t m = ring.size();
        for (size_t k = 0; k < m; ++k) {
            const int a = ring[(k + m - 1) % m], b = ring[k], c = ring[(k + 1) % m];
            if (cross(q[size_t(a)], q[size_t(b)], q[size_t(c)]) <= 1e-14) continue;
            bool inside = false;
            for (int o : ring) {
                if (o == a || o == b || o == c) continue;
                const ON_2dPoint& s = q[size_t(o)];
                if (cross(q[size_t(a)], q[size_t(b)], s) >= 0 && cross(q[size_t(b)], q[size_t(c)], s) >= 0 &&
                    cross(q[size_t(c)], q[size_t(a)], s) >= 0) {
                    inside = true;
                    break;
                }
            }
            if (inside) continue;
            t.push_back({a, b, c});
            ring.erase(ring.begin() + std::ptrdiff_t(k));
            cut = true;
            break;
        }
        if (!cut) break;
    }
    if (ring.size() == 3) t.push_back({ring[0], ring[1], ring[2]});
    else {
        t.clear();
        for (int i = 1; i + 1 < n; ++i) t.push_back({0, i, i + 1});
    }
    return t;
}

// Corners in a row at one point made one; fewer than three: no face.
std::vector<int> cleanFace(std::vector<int> f)
{
    std::vector<int> out;
    for (int i : f)
        if (out.empty() || out.back() != i) out.push_back(i);
    while (out.size() > 1 && out.front() == out.back()) out.pop_back();
    if (out.size() < 3) out.clear();
    return out;
}

// Per point: the edges and faces round it.
struct Around {
    std::vector<std::vector<int>> edges, faces;
};
Around around(const PolyMesh& pm, const PolyEdges& e)
{
    Around a;
    a.edges.resize(pm.v.size());
    a.faces.resize(pm.v.size());
    for (size_t i = 0; i < e.ends.size(); ++i) {
        a.edges[size_t(e.ends[i].first)].push_back(int(i));
        a.edges[size_t(e.ends[i].second)].push_back(int(i));
    }
    for (size_t f = 0; f < pm.f.size(); ++f)
        for (int c : pm.f[f]) a.faces[size_t(c)].push_back(int(f));
    return a;
}

int cornerOf(const std::vector<int>& face, int point)
{
    for (size_t i = 0; i < face.size(); ++i)
        if (face[i] == point) return int(i);
    return -1;
}
int nextOf(const std::vector<int>& face, int point)
{
    const int i = cornerOf(face, point);
    return face[(size_t(i) + 1) % face.size()];
}
int prevOf(const std::vector<int>& face, int point)
{
    const int i = cornerOf(face, point);
    return face[(size_t(i) + face.size() - 1) % face.size()];
}

// The faces round a point in turn, so that each next face g has next(g, v) == prev(f, v) (the order of a face round
// the point that faces the same way as the faces). `closed`: the faces go all the way round. Empty when the faces round
// it do not make one fan.
std::vector<int> fanAround(const PolyMesh& pm, int v, const std::vector<int>& faces, bool& closed)
{
    closed = false;
    if (faces.empty()) return {};
    // Start at a face whose edge (v, next) has no face before it in the turn.
    int start = faces[0];
    for (int f : faces) {
        const int nx = nextOf(pm.f[size_t(f)], v);
        bool hasBefore = false;
        for (int h : faces)
            if (h != f && prevOf(pm.f[size_t(h)], v) == nx) hasBefore = true;
        if (!hasBefore) {
            start = f;
            break;
        }
    }
    std::vector<int> fan{start};
    std::vector<bool> used(pm.f.size(), false);
    used[size_t(start)] = true;
    int cur = start;
    while (true) {
        const int pv = prevOf(pm.f[size_t(cur)], v);
        int nextFace = -1;
        for (int g : faces)
            if (nextOf(pm.f[size_t(g)], v) == pv && g != cur) {
                nextFace = g;
                break;
            }
        if (nextFace < 0) break;
        if (nextFace == start) {
            closed = true;
            break;
        }
        if (used[size_t(nextFace)]) return {};
        used[size_t(nextFace)] = true;
        fan.push_back(nextFace);
        cur = nextFace;
    }
    if (fan.size() != faces.size()) return {};
    return fan;
}

PolyMesh withParents(PolyMesh pm)
{
    if (pm.parent.size() != pm.f.size()) pm.resetParents();
    return pm;
}

// ---- one level of each scheme

// Card 39R: crease edges as point pairs (smaller index first).
using EdgeSet = std::set<std::pair<int, int>>;
std::pair<int, int> edgeKey(int a, int b) { return {std::min(a, b), std::max(a, b)}; }

// Per edge of `e`: whether it is a crease (two faces, in `creases`).
std::vector<bool> creaseFlags(const PolyEdges& e, const EdgeSet& creases)
{
    std::vector<bool> c(e.ends.size(), false);
    if (creases.empty()) return c;
    for (size_t i = 0; i < e.ends.size(); ++i) c[i] = e.faces[i].size() == 2 && creases.count(e.ends[i]) > 0;
    return c;
}

// Card 39R: where a point goes under the sharp rules (Catmull-Clark and Loop alike), from its neighbours along open or
// crease edges: a point on a kept border stays; on two such edges it moves as a curve (1/8, 6/8, 1/8); on three or
// more (a corner), or a border point not on a run of two open edges, it stays. A point on two creases where the crease
// turns by more than `turnLimit` degrees stays too (a corner of the crease line: cut by the curve rule, the faces
// beside it passed through it at the joints of a thickened frame). False: it moves by the smooth rule (no crease, or a
// single one: a dart).
bool sharpPoint(const PolyMesh& pm, const PolyEdges& e, const std::vector<int>& edgesAt, const std::vector<bool>& crease, int v, bool border,
                bool keepBorders, double turnLimit, ON_3dPoint& out)
{
    const ON_3dPoint& P = pm.v[size_t(v)];
    if (border && keepBorders) {
        out = P;
        return true;
    }
    std::vector<int> ends;
    bool creased = false;
    for (int ei : edgesAt) {
        if (!e.naked(ei) && !crease[size_t(ei)]) continue;
        creased = creased || !e.naked(ei);
        ends.push_back(e.ends[size_t(ei)].first == v ? e.ends[size_t(ei)].second : e.ends[size_t(ei)].first);
    }
    if (ends.size() == 2) {
        const ON_3dPoint& p0 = pm.v[size_t(ends[0])];
        const ON_3dPoint& p1 = pm.v[size_t(ends[1])];
        ON_3dVector in = P - p0, onward = p1 - P;
        if (creased && turnLimit < 180 && in.Unitize() && onward.Unitize() && in * onward < std::cos(turnLimit * ON_PI / 180)) {
            out = P;
            return true;
        }
        out = ON_3dPoint((p0.x + 6 * P.x + p1.x) / 8, (p0.y + 6 * P.y + p1.y) / 8, (p0.z + 6 * P.z + p1.z) / 8);
        return true;
    }
    if (ends.size() >= 3 || border) {
        out = P;
        return true;
    }
    return false;
}

PolyMesh ccStep(const PolyMesh& pm, bool keepBorders, bool linear, const EdgeSet& creaseIn = {}, EdgeSet* creaseOut = nullptr, double turnLimit = 180)
{
    const PolyEdges e = polyEdges(pm);
    const Around a = around(pm, e);
    const std::vector<bool> border = borderPoints(pm, e);
    const std::vector<bool> crease = creaseFlags(e, creaseIn);
    const size_t nv = pm.v.size(), ne = e.ends.size(), nf = pm.f.size();
    PolyMesh out;
    out.v.resize(nv + ne + nf);
    std::vector<ON_3dPoint> F(nf);
    for (size_t f = 0; f < nf; ++f) F[f] = out.v[nv + ne + f] = faceCentre(pm, int(f));
    for (size_t i = 0; i < ne; ++i) {
        const ON_3dPoint& p = pm.v[size_t(e.ends[i].first)];
        const ON_3dPoint& q = pm.v[size_t(e.ends[i].second)];
        if (linear || e.naked(int(i)) || crease[i]) out.v[nv + i] = mid(p, q);
        else {
            const ON_3dPoint& f0 = F[size_t(e.faces[i][0])];
            const ON_3dPoint& f1 = F[size_t(e.faces[i][1])];
            out.v[nv + i] = ON_3dPoint((p.x + q.x + f0.x + f1.x) / 4, (p.y + q.y + f0.y + f1.y) / 4, (p.z + q.z + f0.z + f1.z) / 4);
        }
        if (creaseOut && crease[i]) {
            creaseOut->insert(edgeKey(e.ends[i].first, int(nv + i)));
            creaseOut->insert(edgeKey(int(nv + i), e.ends[i].second));
        }
    }
    for (size_t v = 0; v < nv; ++v) {
        const ON_3dPoint& P = pm.v[v];
        out.v[v] = P;
        if (linear || a.faces[v].empty()) continue;
        if (sharpPoint(pm, e, a.edges[v], crease, int(v), border[v], keepBorders, turnLimit, out.v[v])) continue;
        const double n = double(a.edges[v].size());
        ON_3dVector Q(0, 0, 0), R(0, 0, 0);
        for (int f : a.faces[v]) Q += ON_3dVector(F[size_t(f)]);
        Q /= double(a.faces[v].size());
        for (int ei : a.edges[v]) R += ON_3dVector(mid(pm.v[size_t(e.ends[size_t(ei)].first)], pm.v[size_t(e.ends[size_t(ei)].second)]));
        R /= n;
        out.v[v] = ON_3dPoint((Q + 2 * R + (n - 3) * ON_3dVector(P)) / n);
    }
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        for (size_t i = 0; i < n; ++i) {
            const int ein = e.faceEdge[f][(i + n - 1) % n], eout = e.faceEdge[f][i];
            out.f.push_back({c[i], int(nv) + eout, int(nv + ne + f), int(nv) + ein});
            out.parent.push_back(pm.parent[f]);
        }
    }
    return out;
}

// Card 39S: faces that are not triangles cut along their shorter diagonal (a quad) or by ears (larger); old points
// keep their indices. A quad whose diagonals are as long as each other (within a millionth) is cut along the one that
// does not touch its newest point (the largest index: after a Catmull-Clark step, the face's centre), so a square comes
// out as symmetric as it is.
PolyMesh splitShorter(const PolyMesh& pm)
{
    PolyMesh out;
    out.v = pm.v;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        std::vector<std::array<int, 3>> tris;
        if (c.size() == 4) {
            const double d02 = pm.v[size_t(c[0])].DistanceTo(pm.v[size_t(c[2])]), d13 = pm.v[size_t(c[1])].DistanceTo(pm.v[size_t(c[3])]);
            bool use02 = d02 < d13;
            if (std::abs(d02 - d13) <= 1e-6 * std::max(d02, d13)) {
                const int newest = int(std::max_element(c.begin(), c.end()) - c.begin());
                use02 = newest == 1 || newest == 3;
            }
            tris = use02 ? std::vector<std::array<int, 3>>{{0, 1, 2}, {0, 2, 3}} : std::vector<std::array<int, 3>>{{0, 1, 3}, {1, 2, 3}};
        } else tris = faceTriangles(cornersOf(pm, c));
        for (const auto& t : tris) {
            out.f.push_back({c[size_t(t[0])], c[size_t(t[1])], c[size_t(t[2])]});
            out.parent.push_back(pm.parent[f]);
        }
    }
    return out;
}

PolyMesh loopStep(const PolyMesh& in, bool keepBorders, const EdgeSet& creaseIn = {}, EdgeSet* creaseOut = nullptr, double turnLimit = 180,
                  bool linear = false)
{
    PolyMesh pm = in;
    for (const std::vector<int>& f : pm.f)
        if (f.size() != 3) {
            pm = splitShorter(pm);  // only with no Catmull-Clark step before (Level 0 never comes here)
            break;
        }
    const PolyEdges e = polyEdges(pm);
    const Around a = around(pm, e);
    const std::vector<bool> border = borderPoints(pm, e);
    const std::vector<bool> crease = creaseFlags(e, creaseIn);
    const size_t nv = pm.v.size(), ne = e.ends.size();
    PolyMesh out;
    out.v.resize(nv + ne);
    for (size_t i = 0; i < ne; ++i) {
        const int pa = e.ends[i].first, pb = e.ends[i].second;
        const ON_3dPoint& p = pm.v[size_t(pa)];
        const ON_3dPoint& q = pm.v[size_t(pb)];
        if (creaseOut && crease[i]) {
            creaseOut->insert(edgeKey(pa, int(nv + i)));
            creaseOut->insert(edgeKey(int(nv + i), pb));
        }
        if (linear || e.naked(int(i)) || crease[i]) {
            out.v[nv + i] = mid(p, q);
            continue;
        }
        ON_3dVector opp(0, 0, 0);
        for (int f : e.faces[i])
            for (int c : pm.f[size_t(f)])
                if (c != pa && c != pb) opp += ON_3dVector(pm.v[size_t(c)]);
        out.v[nv + i] = ON_3dPoint(0.375 * (ON_3dVector(p) + ON_3dVector(q)) + 0.125 * opp);
    }
    for (size_t v = 0; v < nv; ++v) {
        const ON_3dPoint& P = pm.v[v];
        out.v[v] = P;
        if (linear || a.faces[v].empty()) continue;
        if (sharpPoint(pm, e, a.edges[v], crease, int(v), border[v], keepBorders, turnLimit, out.v[v])) continue;
        const double n = double(a.edges[v].size());
        const double beta = a.edges[v].size() == 3 ? 3.0 / 16.0 : 3.0 / (8.0 * n);
        ON_3dVector sum(0, 0, 0);
        for (int ei : a.edges[v]) sum += ON_3dVector(pm.v[size_t(e.ends[size_t(ei)].first == int(v) ? e.ends[size_t(ei)].second : e.ends[size_t(ei)].first)]);
        out.v[v] = ON_3dPoint((1 - n * beta) * ON_3dVector(P) + beta * sum);
    }
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        const int e0 = int(nv) + e.faceEdge[f][0], e1 = int(nv) + e.faceEdge[f][1], e2 = int(nv) + e.faceEdge[f][2];
        out.f.push_back({c[0], e0, e2});
        out.f.push_back({c[1], e1, e0});
        out.f.push_back({c[2], e2, e1});
        out.f.push_back({e0, e1, e2});
        for (int k = 0; k < 4; ++k) out.parent.push_back(pm.parent[f]);
    }
    return out;
}

PolyMesh dooSabinStep(const PolyMesh& pm, bool keepBorders, const EdgeSet& creaseIn = {}, EdgeSet* creaseOut = nullptr, bool linear = false)
{
    const PolyEdges e = polyEdges(pm);
    const Around a = around(pm, e);
    const std::vector<bool> border = borderPoints(pm, e);
    const std::vector<bool> crease = creaseFlags(e, creaseIn);
    const size_t nv = pm.v.size(), nf = pm.f.size();
    PolyMesh out;
    out.v = pm.v;  // the old points, for the border and the creases (unused ones go in compact())
    std::vector<int> base(nf);
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        base[f] = int(out.v.size());
        // Card 39R: the standard weights (Doo and Sabin 1978), not the corner, its edges' midpoints and the centre.
        for (size_t i = 0; i < n; ++i) {
            ON_3dVector q(0, 0, 0);
            for (size_t j = 0; j < n && !linear; ++j) {
                const double w = i == j ? (double(n) + 5) / (4.0 * double(n))
                                        : (3 + 2 * std::cos(2 * ON_PI * double(int(i) - int(j)) / double(n))) / (4.0 * double(n));
                q += w * ON_3dVector(pm.v[size_t(c[j])]);
            }
            // Card 39R2: the plain step keeps the corner. Card 39R3: a twentieth of the way to the centre, so a point drawn
            // all the way back is not on the old point (the baked mesh made one point of the two: not closed, and the
            // wall could not be measured).
            out.v.push_back(linear ? pm.v[size_t(c[i])] : ON_3dPoint(q));
        }
    }
    auto at = [&](int f, int point) { return base[size_t(f)] + cornerOf(pm.f[size_t(f)], point); };
    // Faces from faces.
    for (size_t f = 0; f < nf; ++f) {
        std::vector<int> face;
        for (size_t i = 0; i < pm.f[f].size(); ++i) face.push_back(base[f] + int(i));
        out.f.push_back(face);
        out.parent.push_back(pm.parent[f]);
    }
    // Faces from edges.
    for (size_t i = 0; i < e.ends.size(); ++i) {
        const std::vector<int>& fs = e.faces[i];
        if (fs.size() == 2 && !crease[i]) {
            // In the first face the edge runs a -> b.
            const int f = fs[0], g = fs[1];
            int pa = e.ends[i].first, pb = e.ends[i].second;
            if (nextOf(pm.f[size_t(f)], pa) != pb) std::swap(pa, pb);
            out.f.push_back({at(f, pb), at(f, pa), at(g, pa), at(g, pb)});
            out.parent.push_back(pm.parent[size_t(f)]);
        } else if ((fs.size() == 1 && keepBorders) || crease[i]) {
            // An open edge kept, or a crease: each side a quad to the old edge, which stays.
            for (int f : fs) {
                int pa = e.ends[i].first, pb = e.ends[i].second;
                if (nextOf(pm.f[size_t(f)], pa) != pb) std::swap(pa, pb);
                out.f.push_back({at(f, pa), pa, pb, at(f, pb)});
                out.parent.push_back(pm.parent[size_t(f)]);
            }
            if (creaseOut && crease[i]) creaseOut->insert(e.ends[i]);
        }
    }
    // Faces from points: the corners of the faces round each point; split where a crease runs between two faces,
    // each piece closed through the old point (as at a kept border).
    for (size_t v = 0; v < nv; ++v) {
        if (a.faces[v].empty()) continue;
        bool closed = false;
        std::vector<int> fan = fanAround(pm, int(v), a.faces[v], closed);
        if (fan.empty()) continue;
        const size_t m = fan.size();
        // after[k]: a crease between fan[k] and the next face round (their shared edge runs from v to prev(fan[k], v)).
        std::vector<bool> after(m, false);
        bool anyCrease = false;
        if (!creaseIn.empty())
            for (size_t k = 0; k < m; ++k) {
                if (!closed && k + 1 == m) continue;
                after[k] = creaseIn.count(edgeKey(int(v), prevOf(pm.f[size_t(fan[k])], int(v)))) > 0;
                anyCrease = anyCrease || after[k];
            }
        if (!anyCrease) {
            if (!closed && (!border[v] || !keepBorders)) continue;
            std::vector<int> face;
            for (int f : fan) face.push_back(at(f, int(v)));
            if (!closed) face.push_back(int(v));
            if (face.size() < 3) continue;
            out.f.push_back(face);
            out.parent.push_back(pm.parent[size_t(fan[0])]);
            continue;
        }
        if (closed) {  // start just after a crease
            size_t k0 = 0;
            while (!after[k0]) ++k0;
            const std::ptrdiff_t by = std::ptrdiff_t((k0 + 1) % m);
            std::rotate(fan.begin(), fan.begin() + by, fan.end());
            std::vector<bool> turned(after.begin() + by, after.end());
            turned.insert(turned.end(), after.begin(), after.begin() + by);
            after = turned;
        }
        std::vector<int> piece;
        bool fromBorder = !closed;  // the first piece of an open fan starts at the open edge
        for (size_t k = 0; k < m; ++k) {
            piece.push_back(at(fan[k], int(v)));
            const bool toBorder = !closed && k + 1 == m;
            if (!after[k] && !toBorder) continue;
            if ((keepBorders || (!fromBorder && !toBorder)) && piece.size() >= 2) {
                piece.push_back(int(v));
                out.f.push_back(piece);
                out.parent.push_back(pm.parent[size_t(fan[k])]);
            }
            piece.clear();
            fromBorder = false;
        }
    }
    return out;
}

// Triangle split (sierpinski: false) and Sierpinski (true).
PolyMesh triStep(const PolyMesh& pm, bool sierpinskiOnly)
{
    const PolyEdges e = polyEdges(pm);
    const size_t nv = pm.v.size(), ne = e.ends.size(), nf = pm.f.size();
    PolyMesh out;
    out.v = pm.v;
    for (const auto& [p, q] : e.ends) out.v.push_back(mid(pm.v[size_t(p)], pm.v[size_t(q)]));
    for (size_t f = 0; f < nf; ++f) out.v.push_back(faceCentre(pm, int(f)));
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        auto E = [&](size_t i) { return int(nv) + e.faceEdge[f][i % n]; };
        for (size_t i = 0; i < n; ++i) {
            out.f.push_back({c[i], E(i), E(i + n - 1)});
            out.parent.push_back(pm.parent[f]);
        }
        if (sierpinskiOnly) continue;
        if (n == 3) {
            out.f.push_back({E(0), E(1), E(2)});
            out.parent.push_back(pm.parent[f]);
        } else
            for (size_t i = 0; i < n; ++i) {
                out.f.push_back({E(i + n - 1), E(i), int(nv + ne + f)});
                out.parent.push_back(pm.parent[f]);
            }
    }
    return out;
}

template <class Step>
PolyMesh repeat(const PolyMesh& pm, int levels, Step step)
{
    PolyMesh cur = withParents(pm);
    for (int l = 0; l < levels; ++l) cur = step(cur);
    cur.compact();
    return cur;
}

std::vector<int> crossingFaces(const PolyMesh& pm, const std::vector<bool>& only, bool sameFace = false);

// Card 39R2: points of faces that pass through others are drawn back towards where the same step without smoothing puts
// them (`lin`: old points stay, new ones at the middle of what they split), halving the way a round, the last rounds
// all the way: a face whose points all sit where the plain split puts them lies on the faces it came from, which did
// not cross. Rounds after the first look only at faces round the points just moved. How many points were drawn back.
int untangle(PolyMesh& out, const std::vector<ON_3dPoint>& lin)
{
    if (lin.size() != out.v.size()) return 0;
    const std::vector<ON_3dPoint> smooth = out.v;
    std::vector<double> t(out.v.size(), 1.0);
    std::vector<bool> look;  // empty: every face
    for (int round = 0; round < 16; ++round) {
        const std::vector<int> bad = crossingFaces(out, look, true);
        if (bad.empty()) break;
        std::vector<bool> touched(out.v.size(), false);
        bool moved = false;
        for (int f : bad)
            for (int c : out.f[size_t(f)]) {
                if (touched[size_t(c)] || t[size_t(c)] == 0 || lin[size_t(c)].DistanceTo(smooth[size_t(c)]) == 0) continue;
                touched[size_t(c)] = true;
                t[size_t(c)] = round >= 10 || t[size_t(c)] < 0.1 ? 0.0 : t[size_t(c)] / 2;
                out.v[size_t(c)] = lin[size_t(c)] + t[size_t(c)] * (smooth[size_t(c)] - lin[size_t(c)]);
                moved = true;
            }
        if (!moved) break;
        look.assign(out.f.size(), false);
        for (size_t f = 0; f < out.f.size(); ++f)
            for (int c : out.f[f])
                if (touched[size_t(c)]) look[f] = true;
    }
    return int(std::count_if(t.begin(), t.end(), [](double x) { return x < 1; }));
}

// Card 39R3: rays from points of a mesh, through a grid of its triangles' boxes.
struct RayGrid {
    std::vector<ON_3dPoint> pts;            // the mesh's points, then the centres of faces of five corners or more
    std::vector<std::array<int, 3>> tris;   // into pts
    double cell = 1, skip = 0;
    ON_3dPoint origin;
    std::unordered_map<long long, std::vector<int>> cells;
    mutable std::vector<int> seen;
    mutable int stamp = 0;

    static long long key(long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); }
    long long at(double v, double o) const { return (long long)std::floor((v - o) / cell); }

    explicit RayGrid(const PolyMesh& pm)
    {
        pts = pm.v;
        ON_BoundingBox all;
        for (const std::vector<int>& f : pm.f) {
            if (f.size() < 3) continue;
            if (f.size() <= 4) {
                tris.push_back({f[0], f[1], f[2]});
                if (f.size() == 4) tris.push_back({f[0], f[2], f[3]});
                continue;
            }
            ON_3dVector c(0, 0, 0);
            for (int i : f) c += ON_3dVector(pm.v[size_t(i)]);
            const int m = int(pts.size());
            pts.push_back(ON_3dPoint(c / double(f.size())));
            for (size_t i = 0; i < f.size(); ++i) tris.push_back({f[i], f[(i + 1) % f.size()], m});
        }
        double size = 0;
        std::vector<ON_BoundingBox> boxes(tris.size());
        for (size_t t = 0; t < tris.size(); ++t) {
            for (int k : tris[t]) boxes[t].Set(pts[size_t(k)], boxes[t].IsValid());
            all.Union(boxes[t]);
            size += boxes[t].Diagonal().Length();
        }
        if (tris.empty()) return;
        const double diag = std::max(all.Diagonal().Length(), 1e-12);
        cell = std::max(size / double(tris.size()), diag / 100);
        skip = 1e-7 * diag;
        origin = all.m_min;
        for (size_t t = 0; t < tris.size(); ++t) {
            const ON_BoundingBox& b = boxes[t];
            for (long long x = at(b.m_min.x, origin.x); x <= at(b.m_max.x, origin.x); ++x)
                for (long long y = at(b.m_min.y, origin.y); y <= at(b.m_max.y, origin.y); ++y)
                    for (long long z = at(b.m_min.z, origin.z); z <= at(b.m_max.z, origin.z); ++z) cells[key(x, y, z)].push_back(int(t));
        }
        seen.assign(tris.size(), 0);
    }

    // How far the ray from point `from` (an index into the mesh's points) along unit `d` goes before it meets a triangle
    // not round that point, up to `reach` (reach: nothing met before it).
    double cast(int from, const ON_3dVector& d, double reach) const
    {
        double best = reach;
        if (tris.empty()) return best;
        ++stamp;
        const ON_3dPoint o = pts[size_t(from)];
        auto test = [&](int t) {
            if (seen[size_t(t)] == stamp) return;
            seen[size_t(t)] = stamp;
            const auto& tr = tris[size_t(t)];
            if (tr[0] == from || tr[1] == from || tr[2] == from) return;
            const ON_3dPoint &a = pts[size_t(tr[0])], &b = pts[size_t(tr[1])], &c = pts[size_t(tr[2])];
            const ON_3dVector e1 = b - a, e2 = c - a, h = ON_CrossProduct(d, e2);
            const double det = e1 * h;
            if (std::abs(det) < 1e-14 * std::max(1e-300, e1.Length() * e2.Length())) return;
            const double f = 1 / det;
            const ON_3dVector s = o - a;
            const double u = f * (s * h);
            if (u < -1e-9 || u > 1 + 1e-9) return;
            const ON_3dVector q = ON_CrossProduct(s, e1);
            const double v = f * (d * q);
            if (v < -1e-9 || u + v > 1 + 1e-9) return;
            const double dist = f * (e2 * q);
            if (dist > skip && dist < best) best = dist;
        };
        // The cells along the segment: walked in steps of half a cell, each with its neighbours.
        const int steps = int(std::ceil(reach / (cell / 2))) + 1;
        std::set<long long> done;
        for (int i = 0; i <= steps && i <= 4000; ++i) {
            const ON_3dPoint p = o + d * (std::min(reach, i * cell / 2));
            const long long cx = at(p.x, origin.x), cy = at(p.y, origin.y), cz = at(p.z, origin.z);
            for (long long x = cx - 1; x <= cx + 1; ++x)
                for (long long y = cy - 1; y <= cy + 1; ++y)
                    for (long long z = cz - 1; z <= cz + 1; ++z) {
                        const long long k = key(x, y, z);
                        if (!done.insert(k).second) continue;
                        if (const auto it = cells.find(k); it != cells.end())
                            for (int t : it->second) test(t);
                    }
        }
        return best;
    }
};

// Card 39R3: with creases, each point moves from where the plain split puts it (`lin`) by at most `share` of the room
// it has the way it goes: the distance a ray from it along its normal (towards where it goes) runs before it meets
// another face of the plain split. A crease's curve rule on long edges (a bar of Face Frames' Point joints is one edge
// 40 long) moves points further than a thickened wall is thick; the two layers' creases moved each their own way and
// the wall between them came down to nothing (and the faces crossed). With at most a quarter of the room each way,
// two points moving towards each other leave at least half the wall each level. The move keeps its direction.
// How many points were held back.
int holdBack(PolyMesh& out, const std::vector<ON_3dPoint>& lin, double share)
{
    if (lin.size() != out.v.size()) return 0;
    PolyMesh plain;
    plain.v = lin;
    plain.f = out.f;
    std::vector<ON_3dVector> normal(lin.size(), ON_3dVector(0, 0, 0));
    for (const std::vector<int>& f : plain.f) {
        const ON_3dVector n = newell(cornersOf(plain, f));
        for (int c : f) normal[size_t(c)] += n;
    }
    // The shortest edge at each point of the plain split.
    ON_BoundingBox box;
    for (const ON_3dPoint& p : lin) box.Set(p, box.IsValid());
    const double tiny = 1e-9 * box.Diagonal().Length();
    std::vector<double> edge(lin.size(), ON_DBL_MAX);
    for (const std::vector<int>& f : plain.f)
        for (size_t i = 0; i < f.size(); ++i) {
            const int a = f[i], b = f[(i + 1) % f.size()];
            const double l = lin[size_t(a)].DistanceTo(lin[size_t(b)]);
            if (l <= tiny) continue;  // Doo-Sabin's plain step: a face's corner on the old point
            edge[size_t(a)] = std::min(edge[size_t(a)], l);
            edge[size_t(b)] = std::min(edge[size_t(b)], l);
        }
    constexpr double sizeShare = 0.5;
    const RayGrid grid(plain);
    int held = 0;
    for (size_t v = 0; v < lin.size(); ++v) {
        ON_3dVector move = out.v[v] - lin[v];
        // No further than a share of its shortest edge: a smooth point beside creases is pulled by the centres of long
        // faces (a bar of Point joints 40 long and 2.8 wide) past the crease, and its faces fold over.
        if (sizeShare > 0 && edge[v] < ON_DBL_MAX && move.Length() > sizeShare * edge[v]) {
            move *= sizeShare * edge[v] / move.Length();
            out.v[v] = lin[v] + move;
            ++held;
        }
        ON_3dVector n = normal[v];
        if (!n.Unitize()) continue;
        const double along = move * n;
        if (std::abs(along) <= grid.skip) continue;
        const double reach = std::abs(along) / share;
        const double room = grid.cast(int(v), along > 0 ? n : -n, reach);
        if (room >= reach) continue;
        out.v[v] = lin[v] + (share * room / std::abs(along)) * move;
        ++held;
    }
    return held;
}

// Card 39R3: whether a quad's plain split (a quad at each corner: the corner, its sides' middles and the centre, each
// cut from its first corner as the baked mesh cuts it) has a triangle turned against the quad (`n`, unit): the next
// level's plain step of a bent quad crosses itself there, and nothing drawn back towards it can undo that.
bool twisted(const PolyMesh& pm, int f, const ON_3dVector& n)
{
    const std::vector<int>& c = pm.f[size_t(f)];
    const ON_3dPoint m = faceCentre(pm, f);
    for (size_t i = 0; i < 4; ++i) {
        const ON_3dPoint& p = pm.v[size_t(c[i])];
        const ON_3dPoint a = mid(p, pm.v[size_t(c[(i + 1) % 4])]), b = mid(pm.v[size_t(c[(i + 3) % 4])], p);
        for (const auto& [u, w] : {std::make_pair(a, m), std::make_pair(m, b)}) {
            ON_3dVector t = ON_CrossProduct(u - p, w - p);
            if (t.Unitize() && t * n < 0.5) return true;
        }
    }
    return false;
}

// Card 39R3: points as the baked mesh keeps them (single precision), so a crossing looked for is the one `check
// printable` finds (two faces that only just touch in double precision can cross in single).
void asBaked(std::vector<ON_3dPoint>& v)
{
    for (ON_3dPoint& p : v) p = ON_3dPoint(double(float(p.x)), double(float(p.y)), double(float(p.z)));
}

// The wall at each point of `pm` (closed, facing out): how far a ray from it along its inward normal runs before it
// meets another face (infinity: none met, or no normal).
std::vector<double> pointWalls(const PolyMesh& pm, double reach)
{
    std::vector<ON_3dVector> normal(pm.v.size(), ON_3dVector(0, 0, 0));
    for (const std::vector<int>& f : pm.f) {
        const ON_3dVector n = newell(cornersOf(pm, f));
        for (int c : f) normal[size_t(c)] += n;
    }
    const RayGrid grid(pm);
    std::vector<double> w(pm.v.size(), ON_DBL_MAX);
    for (size_t v = 0; v < pm.v.size(); ++v) {
        ON_3dVector n = normal[v];
        if (n.Unitize()) w[v] = grid.cast(int(v), -n, reach);
    }
    return w;
}

// Card 39R3: as untangle, and more: a face that turned over against the plain split's (more than 60 degrees), or a
// point whose wall (pointWalls) is less than half the plain split's there, is drawn back too, halving the way a round,
// the last rounds all the way.
int settle(PolyMesh& out, const std::vector<ON_3dPoint>& lin)
{
    if (lin.size() != out.v.size()) return 0;
    PolyMesh plain;
    plain.v = lin;
    plain.f = out.f;
    ON_BoundingBox box;
    for (const ON_3dPoint& p : lin) box.Set(p, box.IsValid());
    const double reach = box.Diagonal().Length() / 10;
    const std::vector<double> wallLin = pointWalls(plain, reach);
    std::vector<ON_3dVector> nLin(plain.f.size());
    for (size_t f = 0; f < plain.f.size(); ++f) nLin[f] = faceNormalOf(plain, int(f));
    std::vector<std::vector<int>> facesAt(out.v.size());
    for (size_t f = 0; f < out.f.size(); ++f)
        for (int c : out.f[f]) facesAt[size_t(c)].push_back(int(f));
    const std::vector<ON_3dPoint> smooth = out.v;
    std::vector<double> t(out.v.size(), 1.0);
    for (int round = 0; round < 40; ++round) {
        asBaked(out.v);
        std::vector<int> bad = crossingFaces(out, {}, true);
        for (size_t f = 0; f < out.f.size(); ++f) {
            if (nLin[f].IsZero()) continue;
            const ON_3dVector n = faceNormalOf(out, int(f));
            if (n * nLin[f] < 0.5 || (out.f[f].size() == 4 && twisted(out, int(f), n))) bad.push_back(int(f));
        }
        std::vector<bool> pull(out.v.size(), false);
        for (int f : bad) {
            // A face whose points are all back already: its neighbours' points too (one of them went through it).
            bool back = true;
            for (int c : out.f[size_t(f)]) back = back && t[size_t(c)] == 0;
            for (int c : out.f[size_t(f)]) {
                pull[size_t(c)] = true;
                if (back)
                    for (int g : facesAt[size_t(c)])
                        for (int d : out.f[size_t(g)]) pull[size_t(d)] = true;
            }
        }
        const std::vector<double> wall = pointWalls(out, reach);
        for (size_t v = 0; v < out.v.size(); ++v)
            if (wallLin[v] < ON_DBL_MAX && wall[v] < 0.5 * wallLin[v]) {
                // The point and the points round it (the wall may be thin because of where they went).
                for (int g : facesAt[v])
                    for (int d : out.f[size_t(g)]) pull[size_t(d)] = true;
            }
        bool moved = false;
        for (size_t c = 0; c < out.v.size(); ++c) {
            if (!pull[c] || t[c] == 0 || lin[c].DistanceTo(smooth[c]) == 0) continue;
            t[c] = round >= 10 || t[c] < 0.1 ? 0.0 : t[c] / 2;
            out.v[c] = lin[c] + t[c] * (smooth[c] - lin[c]);
            moved = true;
        }
        if (!moved) break;
    }
    return int(std::count_if(t.begin(), t.end(), [](double x) { return x < 1; }));
}

// Card 39R: the same, the creases of the input carried down the levels. Card 39R2: with creases, a step's faces that
// pass through each other are untangled (narrow faces between creases, smooth points between points that stay, cross
// at sharp folds); `step(mesh, creases, next, level, linear)`. Looked at up to 200,000 faces a level. Card 39R3: before
// that, every point's move held to a share of the room it has (holdBack).
template <class Step>
PolyMesh repeatCreased(const PolyMesh& pm, int levels, double creaseAngle, Step step)
{
    PolyMesh cur = withParents(pm);
    EdgeSet creases;
    for (const auto& k : creaseEdges(cur, creaseAngle)) creases.insert(k);
    for (int l = 0; l < levels; ++l) {
        EdgeSet next;
        PolyMesh smooth = step(cur, creases, &next, l, false);
        if (!creases.empty() && smooth.f.size() <= 200000) {
            const std::vector<ON_3dPoint> lin = step(cur, creases, nullptr, l, true).v;
            if (holdShare() <= 0) untangle(smooth, lin);  // as card 39R2 left it (for comparing)
            else {
                holdBack(smooth, lin, holdShare());
                settle(smooth, lin);
                // Card 39R3: still crossing, or (before the last level) a quad whose plain split folds (the next level
                // would cross and could not be drawn back out of it): the whole level drawn back towards the plain
                // split, halving, until it is clean; when no share is, the one with the fewest bad faces.
                asBaked(smooth.v);
                auto badFaces = [&] {
                    size_t n = crossingFaces(smooth, {}, true).size();
                    if (l + 1 < levels)
                        for (size_t f = 0; f < smooth.f.size(); ++f)
                            if (smooth.f[f].size() == 4) {
                                const ON_3dVector fn = faceNormalOf(smooth, int(f));
                                if (!fn.IsZero() && twisted(smooth, int(f), fn)) ++n;
                            }
                    return n;
                };
                size_t fewest = badFaces();
                if (fewest > 0) {
                    const std::vector<ON_3dPoint> settled = smooth.v;
                    std::vector<ON_3dPoint> best = smooth.v;
                    for (double s = 0.5; s > 0.01 && fewest > 0; s /= 2) {
                        for (size_t v = 0; v < lin.size(); ++v) smooth.v[v] = lin[v] + s * (settled[v] - lin[v]);
                        asBaked(smooth.v);
                        const size_t n = badFaces();
                        if (n < fewest) {
                            fewest = n;
                            best = smooth.v;
                        }
                    }
                    smooth.v = best;
                }
            }
        }
        cur = std::move(smooth);
        creases = std::move(next);
    }
    cur.compact();
    return cur;
}

// The normal and the offset scale at each point (as OffsetMesh works them out).
MeshOffsetDirections directions(const PolyMesh& pm)
{
    const ON_Mesh m = meshFromPoly(pm);
    MeshOffsetDirections d = meshOffsetDirections(m);
    d.normal.resize(pm.v.size(), ON_3dVector(0, 0, 0));
    d.scale.resize(pm.v.size(), 1.0);
    return d;
}

// Points close together found through a grid of cells `tolerance` wide.
struct PointGrid {
    double cell;
    std::unordered_map<long long, std::vector<int>> cells;
    std::vector<ON_3dPoint> points;
    explicit PointGrid(double tol) : cell(std::max(tol, 1e-12)) {}
    static long long key(long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); }
    int find(const ON_3dPoint& p, double tol) const
    {
        const long long cx = (long long)std::floor(p.x / cell), cy = (long long)std::floor(p.y / cell), cz = (long long)std::floor(p.z / cell);
        int best = -1;
        double bestD = tol;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = cells.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == cells.end()) continue;
                    for (int i : it->second) {
                        const double d = points[size_t(i)].DistanceTo(p);
                        if (d <= bestD) bestD = d, best = i;
                    }
                }
        return best;
    }
    int add(const ON_3dPoint& p, double tol)
    {
        const int f = find(p, tol);
        if (f >= 0) return f;
        points.push_back(p);
        const long long cx = (long long)std::floor(p.x / cell), cy = (long long)std::floor(p.y / cell), cz = (long long)std::floor(p.z / cell);
        cells[key(cx, cy, cz)].push_back(int(points.size()) - 1);
        return int(points.size()) - 1;
    }
};

}  // namespace

std::vector<std::array<int, 3>> earTriangles(const std::vector<ON_3dPoint>& p) { return faceTriangles(p); }

std::vector<std::array<int, 3>> ngonTriangles(const std::vector<ON_3dPoint>& p, bool* centre)
{
    if (centre) *centre = false;
    const int n = int(p.size());
    if (n < 5) return faceTriangles(p);
    // Seen from the corners' average, every side must turn the way the face does (Newell's normal), by more than a
    // sliver: then the fan round it covers the face once, each triangle its own part.
    ON_3dVector nz = newell(p);
    if (!nz.Unitize()) return faceTriangles(p);
    ON_3dVector s(0, 0, 0);
    for (const ON_3dPoint& q : p) s += ON_3dVector(q);
    const ON_3dPoint c(s / double(n));
    for (int i = 0; i < n; ++i) {
        const ON_3dVector a = p[size_t(i)] - c, b = p[size_t((i + 1) % n)] - c;
        const double turn = ON_CrossProduct(a, b) * nz;
        if (!(turn > 1e-3 * a.Length() * b.Length())) return faceTriangles(p);
    }
    std::vector<std::array<int, 3>> t;
    for (int i = 0; i < n; ++i) t.push_back({i, (i + 1) % n, n});
    if (centre) *centre = true;
    return t;
}

void setAngleWeightedNormals(ON_Mesh& m)
{
    const int nv = m.m_V.Count();
    std::vector<ON_3dVector> sum(size_t(nv), ON_3dVector(0, 0, 0));
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        if (!f.IsValid(nv)) continue;
        const int k = f.IsTriangle() ? 3 : 4;
        for (int i = 0; i < k; ++i) {
            const int v = f.vi[i];
            const ON_3dPoint P = m.Vertex(v);
            const ON_3dVector a = ON_3dPoint(m.Vertex(f.vi[(i + 1) % k])) - P, b = ON_3dPoint(m.Vertex(f.vi[(i + k - 1) % k])) - P;
            ON_3dVector n = ON_CrossProduct(a, b);
            const double la = a.Length(), lb = b.Length();
            if (!n.Unitize() || !(la > 0) || !(lb > 0)) continue;
            const double angle = std::acos(std::clamp((a * b) / (la * lb), -1.0, 1.0));
            sum[size_t(v)] += angle * n;
        }
    }
    m.m_N.SetCount(0);
    m.m_N.Reserve(nv);
    for (int v = 0; v < nv; ++v) {
        ON_3dVector n = sum[size_t(v)];
        if (!n.Unitize()) n = ON_3dVector::ZAxis;
        m.m_N.Append(ON_3fVector(n));
    }
}

// ---- PolyMesh

void PolyMesh::resetParents()
{
    parent.resize(f.size());
    std::iota(parent.begin(), parent.end(), 0);
}

void PolyMesh::compact()
{
    // Used points keep their order.
    std::vector<int> index(v.size(), -1);
    for (const std::vector<int>& face : f)
        for (int c : face) index[size_t(c)] = 0;
    std::vector<ON_3dPoint> kept;
    for (size_t i = 0; i < v.size(); ++i)
        if (index[i] == 0) {
            index[i] = int(kept.size());
            kept.push_back(v[i]);
        }
    for (std::vector<int>& face : f)
        for (int& c : face) c = index[size_t(c)];
    v = std::move(kept);
}

PolyMesh polyFromMesh(const ON_Mesh& mesh)
{
    PolyMesh pm;
    const ON_MeshTopology& top = mesh.Topology();
    const int nv = mesh.m_V.Count();
    if (top.m_topv.Count() == 0 || top.m_topv_map.Count() != nv) return pm;
    pm.v.reserve(size_t(top.m_topv.Count()));
    for (int t = 0; t < top.m_topv.Count(); ++t) pm.v.push_back(mesh.Vertex(top.m_topv[t].m_vi[0]));
    auto tv = [&](int vi) { return vi >= 0 && vi < nv ? top.m_topv_map[vi] : -1; };
    const int nf = mesh.m_F.Count();
    std::vector<int> ngonOf(size_t(nf), -1);
    const int ngons = mesh.NgonCount();
    for (int k = 0; k < ngons; ++k)
        if (const ON_MeshNgon* g = mesh.Ngon(unsigned(k)))
            for (unsigned i = 0; i < g->m_Fcount; ++i)
                if (int(g->m_fi[i]) < nf) ngonOf[size_t(g->m_fi[i])] = k;
    std::vector<bool> done(size_t(std::max(ngons, 0)), false);
    for (int fi = 0; fi < nf; ++fi) {
        std::vector<int> face;
        const int k = ngonOf[size_t(fi)];
        if (k >= 0) {
            if (done[size_t(k)]) continue;
            done[size_t(k)] = true;
            const ON_MeshNgon* g = mesh.Ngon(unsigned(k));
            for (unsigned i = 0; i < g->m_Vcount; ++i) face.push_back(tv(int(g->m_vi[i])));
        } else {
            const ON_MeshFace& F = mesh.m_F[fi];
            if (!F.IsValid(nv)) continue;
            const int n = F.IsTriangle() ? 3 : 4;
            for (int i = 0; i < n; ++i) face.push_back(tv(F.vi[i]));
        }
        if (std::find(face.begin(), face.end(), -1) != face.end()) continue;
        face = cleanFace(std::move(face));
        if (face.empty()) continue;
        pm.f.push_back(std::move(face));
    }
    pm.resetParents();
    // Card 39S: an n-gon's inner points (meshFromPoly's centres) are in no face of it.
    if (ngons > 0) {
        std::vector<char> used(pm.v.size(), 0);
        for (const auto& f : pm.f)
            for (int c : f) used[size_t(c)] = 1;
        if (std::find(used.begin(), used.end(), 0) != used.end()) pm.compact();
    }
    return pm;
}

ON_Mesh meshFromPoly(const PolyMesh& pm)
{
    ON_Mesh m;
    m.m_V.Reserve(int(pm.v.size()));
    for (const ON_3dPoint& p : pm.v) m.SetVertex(m.m_V.Count(), p);
    std::vector<std::pair<std::vector<unsigned>, std::vector<unsigned>>> ngons;  // corners, faces
    for (const std::vector<int>& face : pm.f) {
        if (face.size() == 3) m.SetTriangle(m.m_F.Count(), face[0], face[1], face[2]);
        else if (face.size() == 4) m.SetQuad(m.m_F.Count(), face[0], face[1], face[2], face[3]);
        else if (face.size() > 4) {
            // Card 39S: a fan round a point at the centre where the centre sees every side (ngonTriangles).
            const std::vector<ON_3dPoint> corners = cornersOf(pm, face);
            bool centre = false;
            const auto tris = ngonTriangles(corners, &centre);
            int mid = -1;
            if (centre) {
                ON_3dVector s(0, 0, 0);
                for (const ON_3dPoint& q : corners) s += ON_3dVector(q);
                mid = m.m_V.Count();
                m.SetVertex(mid, ON_3dPoint(s / double(corners.size())));
            }
            auto at = [&](int k) { return k == int(face.size()) ? mid : face[size_t(k)]; };
            std::vector<unsigned> fi;
            for (const auto& t : tris) {
                fi.push_back(unsigned(m.m_F.Count()));
                m.SetTriangle(m.m_F.Count(), at(t[0]), at(t[1]), at(t[2]));
            }
            ngons.push_back({std::vector<unsigned>(face.begin(), face.end()), fi});
        }
    }
    for (const auto& [vi, fi] : ngons) m.AddNgon(unsigned(vi.size()), vi.data(), unsigned(fi.size()), fi.data());
    m.ComputeFaceNormals();
    setAngleWeightedNormals(m);  // card 39S: a sliver counts for its narrow corner, not as much as a wide face
    return m;
}

ON_3dPoint faceCentre(const PolyMesh& pm, int face)
{
    ON_3dVector s(0, 0, 0);
    const std::vector<int>& c = pm.f[size_t(face)];
    for (int i : c) s += ON_3dVector(pm.v[size_t(i)]);
    return c.empty() ? ON_3dPoint::Origin : ON_3dPoint(s / double(c.size()));
}

ON_3dVector faceNormalOf(const PolyMesh& pm, int face)
{
    ON_3dVector n = newell(cornersOf(pm, pm.f[size_t(face)]));
    if (!n.Unitize()) return ON_3dVector(0, 0, 0);
    return n;
}

double faceAreaOf(const PolyMesh& pm, int face) { return newell(cornersOf(pm, pm.f[size_t(face)])).Length() / 2; }

PolyEdges polyEdges(const PolyMesh& pm)
{
    PolyEdges e;
    std::map<std::pair<int, int>, int> index;
    e.faceEdge.resize(pm.f.size());
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        for (size_t i = 0; i < c.size(); ++i) {
            const int a = c[i], b = c[(i + 1) % c.size()];
            const std::pair<int, int> key(std::min(a, b), std::max(a, b));
            auto it = index.find(key);
            if (it == index.end()) {
                it = index.emplace(key, int(e.ends.size())).first;
                e.ends.push_back(key);
                e.faces.emplace_back();
            }
            e.faces[size_t(it->second)].push_back(int(f));
            e.faceEdge[f].push_back(it->second);
        }
    }
    return e;
}

std::vector<bool> borderPoints(const PolyMesh& pm, const PolyEdges& e)
{
    std::vector<bool> b(pm.v.size(), false);
    for (size_t i = 0; i < e.ends.size(); ++i)
        if (e.naked(int(i))) b[size_t(e.ends[i].first)] = b[size_t(e.ends[i].second)] = true;
    return b;
}

// ---- subdivision

std::vector<std::pair<int, int>> creaseEdges(const PolyMesh& pm, double creaseAngle)
{
    std::vector<std::pair<int, int>> out;
    if (!(creaseAngle > 0)) return out;
    const double limit = std::cos(std::min(creaseAngle, 180.0) * ON_PI / 180);
    const PolyEdges e = polyEdges(pm);
    std::vector<ON_3dVector> n(pm.f.size());
    for (size_t f = 0; f < pm.f.size(); ++f) n[f] = faceNormalOf(pm, int(f));
    for (size_t i = 0; i < e.ends.size(); ++i) {
        if (e.faces[i].size() != 2) continue;
        const ON_3dVector& a = n[size_t(e.faces[i][0])];
        const ON_3dVector& b = n[size_t(e.faces[i][1])];
        if (a.IsZero() || b.IsZero()) continue;
        if (a * b < limit) out.push_back(e.ends[i]);
    }
    return out;
}

PolyMesh catmullClark(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle)
{
    return repeatCreased(pm, levels, creaseAngle, [&](const PolyMesh& m, const EdgeSet& c, EdgeSet* next, int, bool linear) {
        return ccStep(m, keepBorders, linear, c, next, creaseAngle);
    });
}

int flipFlatTriangles(PolyMesh& pm)
{
    int flips = 0;
    const size_t F = pm.f.size();
    auto normal = [&](size_t fi) {
        const auto& t = pm.f[fi];
        ON_3dVector n = ON_CrossProduct(pm.v[size_t(t[1])] - pm.v[size_t(t[0])], pm.v[size_t(t[2])] - pm.v[size_t(t[0])]);
        return n.Unitize() ? n : ON_3dVector::ZeroVector;
    };
    auto angle = [&](int at, int a, int b) {
        const ON_3dVector u = pm.v[size_t(a)] - pm.v[size_t(at)], w = pm.v[size_t(b)] - pm.v[size_t(at)];
        return std::atan2(ON_CrossProduct(u, w).Length(), u * w);
    };
    for (int pass = 0; pass < 200; ++pass) {
        // Directed edge (a, b) -> the triangle that has it.
        std::map<std::pair<int, int>, size_t> side;
        for (size_t fi = 0; fi < F; ++fi)
            if (pm.f[fi].size() == 3)
                for (size_t k = 0; k < 3; ++k) side[{pm.f[fi][k], pm.f[fi][(k + 1) % 3]}] = fi;
        std::vector<char> touched(F, 0);
        int now = 0;
        for (const auto& [ab, t1] : side) {
            const auto [a, b] = ab;
            if (a > b || touched[t1]) continue;
            const auto it = side.find({b, a});
            if (it == side.end() || touched[it->second] || it->second == t1) continue;
            const size_t t2 = it->second;
            int c = -1, d = -1;
            for (int x : pm.f[t1])
                if (x != a && x != b) c = x;
            for (int x : pm.f[t2])
                if (x != a && x != b) d = x;
            if (c < 0 || d < 0 || c == d || side.count({c, d}) || side.count({d, c})) continue;
            const ON_3dVector n1 = normal(t1), n2 = normal(t2);
            if (n1.IsZero() || n2.IsZero() || n1 * n2 < 1 - 1e-9) continue;  // not flat together
            if (angle(c, a, b) + angle(d, b, a) <= ON_PI + 1e-9) continue;  // already the short way
            // The other diagonal must lie inside: both new triangles face as the old did, and have area.
            const std::vector<int> f1{a, d, c}, f2{d, b, c};
            auto faces = [&](const std::vector<int>& t) {
                const ON_3dVector n = ON_CrossProduct(pm.v[size_t(t[1])] - pm.v[size_t(t[0])], pm.v[size_t(t[2])] - pm.v[size_t(t[0])]);
                const double ab2 = (pm.v[size_t(a)] - pm.v[size_t(b)]).LengthSquared();
                return n * n1 > 1e-9 * ab2;
            };
            if (!faces(f1) || !faces(f2)) continue;
            pm.f[t1] = f1, pm.f[t2] = f2;
            touched[t1] = touched[t2] = 1;
            ++now;
        }
        flips += now;
        if (!now) break;
    }
    return flips;
}

int relaxFlatTriangles(PolyMesh& pm, int rounds)
{
    int total = 0;
    auto smallestAngle = [&](const std::vector<int>& t) {
        const ON_3dPoint &A = pm.v[size_t(t[0])], &B = pm.v[size_t(t[1])], &C = pm.v[size_t(t[2])];
        const double a = B.DistanceTo(C), b = C.DistanceTo(A), c = A.DistanceTo(B);
        if (!(a > 0 && b > 0 && c > 0)) return 0.0;
        const double angA = std::acos(std::clamp((b * b + c * c - a * a) / (2 * b * c), -1.0, 1.0));
        const double angB = std::acos(std::clamp((a * a + c * c - b * b) / (2 * a * c), -1.0, 1.0));
        return std::min({angA, angB, ON_PI - angA - angB});
    };
    auto normalOf = [&](const std::vector<int>& t) {
        ON_3dVector n = ON_CrossProduct(pm.v[size_t(t[1])] - pm.v[size_t(t[0])], pm.v[size_t(t[2])] - pm.v[size_t(t[0])]);
        return n.Unitize() ? n : ON_3dVector::ZeroVector;
    };
    for (int r = 0; r < rounds; ++r) {
        const PolyEdges e = polyEdges(pm);
        const std::vector<bool> border = borderPoints(pm, e);
        std::vector<std::vector<int>> at(pm.v.size()), nb(pm.v.size());
        for (size_t f = 0; f < pm.f.size(); ++f)
            for (int c : pm.f[f]) at[size_t(c)].push_back(int(f));
        for (const auto& [a, b] : e.ends) nb[size_t(a)].push_back(b), nb[size_t(b)].push_back(a);
        int moved = 0;
        for (size_t v = 0; v < pm.v.size(); ++v) {
            if (border[v] || at[v].size() < 3 || nb[v].size() < 3) continue;
            bool flat = true;
            ON_3dVector n0 = ON_3dVector::ZeroVector;
            for (int f : at[v]) {
                if (pm.f[size_t(f)].size() != 3) {
                    flat = false;
                    break;
                }
                const ON_3dVector n = normalOf(pm.f[size_t(f)]);
                if (n.IsZero()) {
                    flat = false;
                    break;
                }
                if (n0.IsZero()) n0 = n;
                else if (n * n0 < 1 - 1e-9) flat = false;
            }
            if (!flat) continue;
            ON_3dVector mid(0, 0, 0);
            for (int q : nb[v]) mid += ON_3dVector(pm.v[size_t(q)]);
            mid /= double(nb[v].size());
            ON_3dVector d = ON_3dPoint(mid) - pm.v[v];
            d -= (d * n0) * n0;  // in the plane
            double before = 1e300;
            for (int f : at[v]) before = std::min(before, smallestAngle(pm.f[size_t(f)]));
            const ON_3dPoint old = pm.v[v];
            for (double w : {1.0, 0.5, 0.25}) {
                pm.v[v] = old + w * d;
                double worst = 1e300;
                bool ok = true;
                for (int f : at[v]) {
                    const ON_3dVector n = normalOf(pm.f[size_t(f)]);
                    if (n.IsZero() || n * n0 < 1 - 1e-9) {
                        ok = false;
                        break;
                    }
                    worst = std::min(worst, smallestAngle(pm.f[size_t(f)]));
                }
                if (ok && worst >= before - 1e-12 && old.DistanceTo(pm.v[v]) > 0) {
                    ++moved;
                    break;
                }
                pm.v[v] = old;
            }
        }
        flipFlatTriangles(pm);
        total += moved;
        if (!moved) break;
    }
    return total;
}

PolyMesh loopSubdivide(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle)
{
    bool mixed = false;
    for (const auto& f : pm.f) mixed = mixed || f.size() != 3;
    // Card 39S: a mesh with faces that are not triangles goes through one Catmull-Clark step first (its first level),
    // its quads then cut along their shorter diagonal, then Loop. Measured on the user's graph against a fan round each
    // face's centre (39R) and the shorter diagonal straight away: the smoothest of the three (docs/commands/batch39_plan.md).
    return repeatCreased(pm, levels, creaseAngle, [&](const PolyMesh& m, const EdgeSet& c, EdgeSet* next, int level, bool linear) {
        if (mixed && level == 0) {
            // The diagonals chosen on the smooth step, so the plain one has the same faces. Card 39R3: with creases, on
            // the plain step: a quad of the plain split that is not convex (a face's centre near its side) cut along
            // its longer diagonal folded over, and drawing points back towards it could not undo that.
            const bool byPlain = !c.empty() && holdShare() > 0;
            PolyMesh cut = splitShorter(ccStep(m, keepBorders, byPlain, c, nullptr, creaseAngle));
            const PolyMesh smooth = ccStep(m, keepBorders, linear, c, linear ? nullptr : next, creaseAngle);
            cut.v = smooth.v;
            return cut;
        }
        return loopStep(m, keepBorders, c, next, creaseAngle, linear);
    });
}

PolyMesh dooSabin(const PolyMesh& pm, int levels, bool keepBorders, double creaseAngle)
{
    return repeatCreased(pm, levels, creaseAngle, [&](const PolyMesh& m, const EdgeSet& c, EdgeSet* next, int, bool linear) {
        return dooSabinStep(m, keepBorders, c, next, linear);
    });
}

PolyMesh quadSplit(const PolyMesh& pm, int levels)
{
    return repeat(pm, levels, [](const PolyMesh& m) { return ccStep(m, true, true); });
}

PolyMesh triangleSplit(const PolyMesh& pm, int levels)
{
    return repeat(pm, levels, [](const PolyMesh& m) { return triStep(m, false); });
}

PolyMesh sierpinski(const PolyMesh& pm, int levels)
{
    return repeat(pm, levels, [](const PolyMesh& m) { return triStep(m, true); });
}

PolyMesh triangleDivide(const PolyMesh& in, int n)
{
    const PolyMesh pm = withParents(in);
    PolyMesh out;
    out.v = pm.v;
    // The n - 1 points inside each edge, from its smaller corner to its larger, made once and shared by both faces.
    std::map<std::pair<int, int>, std::vector<int>> inside;
    auto edgePoint = [&](int a, int b, int k) {  // the k-th of n parts from a to b (0 < k < n)
        const bool flip = a > b;
        const std::pair<int, int> key = flip ? std::make_pair(b, a) : std::make_pair(a, b);
        auto it = inside.find(key);
        if (it == inside.end()) {
            std::vector<int> ids;
            const ON_3dPoint p = pm.v[size_t(key.first)], q = pm.v[size_t(key.second)];
            for (int i = 1; i < n; ++i) {
                const double t = double(i) / n;
                ids.push_back(int(out.v.size()));
                out.v.push_back(ON_3dPoint(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, p.z + (q.z - p.z) * t));
            }
            it = inside.emplace(key, std::move(ids)).first;
        }
        return it->second[size_t(flip ? n - k : k) - 1];
    };
    auto triangle = [&](int A, int B, int C, int parent) {
        // Grid points P(i, j) = A + (B - A) i / n + (C - A) j / n, i + j <= n.
        std::vector<int> id(size_t((n + 1) * (n + 1)), -1);
        auto at = [&](int i, int j) -> int& { return id[size_t(i * (n + 1) + j)]; };
        const ON_3dPoint a = pm.v[size_t(A)], b = pm.v[size_t(B)], c = pm.v[size_t(C)];
        for (int i = 0; i <= n; ++i)
            for (int j = 0; i + j <= n; ++j) {
                int& slot = at(i, j);
                if (i == 0 && j == 0) slot = A;
                else if (i == n) slot = B;
                else if (j == n) slot = C;
                else if (j == 0) slot = edgePoint(A, B, i);
                else if (i == 0) slot = edgePoint(A, C, j);
                else if (i + j == n) slot = edgePoint(B, C, j);
                else {
                    const double s = double(i) / n, t = double(j) / n;
                    slot = int(out.v.size());
                    out.v.push_back(ON_3dPoint(a.x + (b.x - a.x) * s + (c.x - a.x) * t, a.y + (b.y - a.y) * s + (c.y - a.y) * t,
                                               a.z + (b.z - a.z) * s + (c.z - a.z) * t));
                }
            }
        for (int i = 0; i < n; ++i)
            for (int j = 0; i + j < n; ++j) {
                out.f.push_back({at(i, j), at(i + 1, j), at(i, j + 1)});
                out.parent.push_back(parent);
                if (i + j + 2 <= n) {
                    out.f.push_back({at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
                    out.parent.push_back(parent);
                }
            }
    };
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        for (size_t i = 1; i + 1 < c.size(); ++i) triangle(c[0], c[i], c[i + 1], pm.parent[f]);
    }
    out.compact();
    return out;
}

double subdividedFaceCount(const PolyMesh& pm, int levels, const std::string& scheme)
{
    double corners = 0, faces = double(pm.f.size());
    bool allTriangles = true;
    for (const std::vector<int>& f : pm.f) {
        corners += double(f.size());
        allTriangles = allTriangles && f.size() == 3;
    }
    // Card 39S: Loop on a mesh with other faces makes a Catmull-Clark step first (a quad per corner, two triangles each).
    const double tris = allTriangles ? faces : corners / 2;
    if (levels <= 0) return faces;
    const double more = std::pow(4.0, levels - 1);
    if (scheme == "loop") return tris * 4 * more;
    if (scheme == "sierpinski") return corners * std::pow(3.0, levels - 1);
    if (scheme == "triangle") return 2 * corners * more;
    if (scheme == "divide") return (corners - 2 * faces) * levels * levels;  // card 38B: n * n per triangle of a fan
    if (scheme == "doosabin") return (faces + corners * 2) * std::pow(4.0, levels - 1);  // faces + edges + points, about
    return corners * more;  // Catmull-Clark, quad split
}

// ---- changing faces

PolyMesh dualMesh(const PolyMesh& in)
{
    const PolyMesh pm = withParents(in);
    const PolyEdges e = polyEdges(pm);
    const Around a = around(pm, e);
    const std::vector<bool> border = borderPoints(pm, e);
    PolyMesh out;
    for (size_t f = 0; f < pm.f.size(); ++f) out.v.push_back(faceCentre(pm, int(f)));
    for (size_t v = 0; v < pm.v.size(); ++v) {
        if (border[v] || a.faces[v].size() < 3) continue;
        bool closed = false;
        const std::vector<int> fan = fanAround(pm, int(v), a.faces[v], closed);
        if (!closed || fan.size() < 3) continue;
        out.f.push_back(fan);
        out.parent.push_back(int(v));
    }
    out.compact();
    return out;
}

double perItem(const std::vector<double>& values, size_t i)
{
    if (values.empty()) return 0;
    return values[std::min(i, values.size() - 1)];
}

namespace {

// Card 39R: the inside of a flat polygon (2D, counter-clockwise) `width` in from each side. Sides whose inset would run
// backwards (shorter than nothing: a short side between two others) are dropped and their neighbours meet instead.
// `corner[k]`: the inside point for the polygon's corner k (corners next to a dropped side share one); `points` the
// inside points in order. False when fewer than three sides are left (the width is too large for the polygon).
bool insetPolygon(const std::vector<ON_2dPoint>& p, double width, std::vector<int>& corner, std::vector<ON_2dPoint>& points)
{
    const size_t n = p.size();
    std::vector<ON_2dVector> dir(n), inward(n);
    for (size_t k = 0; k < n; ++k) {
        ON_2dVector d = p[(k + 1) % n] - p[k];
        if (!d.Unitize()) d = ON_2dVector(1, 0);
        dir[k] = d;
        inward[k] = ON_2dVector(-d.y, d.x);
    }
    // Where the inset lines of sides i and j meet (parallel: the point inset from side j's start).
    auto meet = [&](size_t i, size_t j) {
        const ON_2dPoint a = p[i] + width * inward[i], b = p[j] + width * inward[j];
        const double den = dir[i].x * dir[j].y - dir[i].y * dir[j].x;
        if (std::abs(den) < 1e-12) return b;
        const double t = ((b.x - a.x) * dir[j].y - (b.y - a.y) * dir[j].x) / den;
        return a + t * dir[i];
    };
    std::vector<size_t> live(n);
    std::iota(live.begin(), live.end(), size_t(0));
    while (live.size() >= 3) {
        const size_t m = live.size();
        double worst = 0;
        size_t drop = m;
        for (size_t k = 0; k < m; ++k) {
            const size_t prev = live[(k + m - 1) % m], cur = live[k], next = live[(k + 1) % m];
            const double len = (meet(cur, next) - meet(prev, cur)) * dir[cur];
            if (len < worst) worst = len, drop = k;
        }
        if (drop == m) break;
        live.erase(live.begin() + std::ptrdiff_t(drop));
    }
    if (live.size() < 3) return false;
    const size_t m = live.size();
    points.clear();
    corner.assign(n, -1);
    // The inside point between live sides live[k - 1] and live[k] serves the polygon's corners from live[k - 1] + 1 to
    // live[k].
    for (size_t k = 0; k < m; ++k) {
        const size_t prev = live[(k + m - 1) % m], cur = live[k];
        points.push_back(meet(prev, cur));
        for (size_t c = (prev + 1) % n;; c = (c + 1) % n) {
            corner[c] = int(points.size()) - 1;
            if (c == cur) break;
        }
    }
    return true;
}

// The node-joint frames (FrameJoints::Node).
PolyMesh frameNodes(const PolyMesh& pm, const std::vector<double>& widths, bool byRatio, PolyMesh* openings, int* clamped)
{
    const PolyEdges e = polyEdges(pm);
    const Around a = around(pm, e);
    const size_t nv = pm.v.size(), nf = pm.f.size();
    // Each face's width.
    std::vector<double> w(nf);
    for (size_t f = 0; f < nf; ++f) {
        w[f] = perItem(widths, f);
        if (byRatio) {  // that share of the way from the sides to the centre (the nearest side)
            const ON_3dPoint F = faceCentre(pm, int(f));
            double nearest = ON_DBL_MAX;
            const std::vector<int>& c = pm.f[f];
            for (size_t i = 0; i < c.size(); ++i)
                nearest = std::min(nearest, ON_Line(pm.v[size_t(c[i])], pm.v[size_t(c[(i + 1) % c.size()])]).DistanceTo(F));
            w[f] = std::clamp(w[f], 0.0, 1.0) * nearest;
        }
    }
    // How far from each point the frames stop: a width, more at a sharp corner (so the hole's corner there is cut too
    // rather than running to a point), at most 0.4 of the shortest edge at the point.
    std::vector<double> r(nv, 0.0);
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint& P = pm.v[size_t(c[i])];
            ON_3dVector u = pm.v[size_t(c[(i + n - 1) % n])] - P, t = pm.v[size_t(c[(i + 1) % n])] - P;
            double need = w[f];
            if (u.Unitize() && t.Unitize()) {
                const double theta = std::acos(std::clamp(u * t, -1.0, 1.0));
                // A cut of length 2 r sin(theta / 2) between two sides at (pi + theta) / 2 keeps an inset side when it
                // is longer than 2 w cot((pi + theta) / 4); a quarter width more.
                if (theta > 1e-6 && theta < ON_PI - 1e-6)
                    need = std::max(need, w[f] * (1 / std::tan((ON_PI + theta) / 4) + 0.25) / std::sin(theta / 2));
            }
            r[size_t(c[i])] = std::max(r[size_t(c[i])], need);
        }
    }
    for (size_t v = 0; v < nv; ++v) {
        double shortest = ON_DBL_MAX;
        for (int ei : a.edges[v]) shortest = std::min(shortest, pm.v[size_t(e.ends[size_t(ei)].first)].DistanceTo(pm.v[size_t(e.ends[size_t(ei)].second)]));
        if (shortest < ON_DBL_MAX) r[v] = std::min(r[v], 0.4 * shortest);
    }
    PolyMesh out;
    out.v = pm.v;  // the points themselves close nodes on open edges (unused ones go in compact())
    // Each edge's two points, near its first and near its second end.
    std::vector<std::array<int, 2>> near(e.ends.size());
    for (size_t i = 0; i < e.ends.size(); ++i) {
        const ON_3dPoint& p = pm.v[size_t(e.ends[i].first)];
        const ON_3dPoint& q = pm.v[size_t(e.ends[i].second)];
        ON_3dVector d = q - p;
        if (!d.Unitize()) d = ON_3dVector(0, 0, 0);
        near[i][0] = int(out.v.size());
        out.v.push_back(p + r[size_t(e.ends[i].first)] * d);
        near[i][1] = int(out.v.size());
        out.v.push_back(q - r[size_t(e.ends[i].second)] * d);
    }
    std::map<std::pair<int, int>, int> edgeOf;
    for (size_t i = 0; i < e.ends.size(); ++i) edgeOf[e.ends[i]] = int(i);
    // The point on edge (v, w) near v.
    auto nearPoint = [&](int v, int other) {
        const int i = edgeOf.at({std::min(v, other), std::max(v, other)});
        return near[size_t(i)][e.ends[size_t(i)].first == v ? 0 : 1];
    };
    if (openings) *openings = PolyMesh();
    int clampedCount = 0;
    // The frames: round each face, the cut corners, and inside them the hole.
    for (size_t f = 0; f < nf; ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        std::vector<int> ring;
        for (size_t i = 0; i < n; ++i) {
            ring.push_back(nearPoint(c[i], c[(i + n - 1) % n]));
            ring.push_back(nearPoint(c[i], c[(i + 1) % n]));
        }
        // In the face's plane.
        const ON_3dPoint F = faceCentre(pm, int(f));
        ON_3dVector N = faceNormalOf(pm, int(f)), X = pm.v[size_t(c[0])] - F;
        X = X - (X * N) * N;
        if (N.IsZero() || !X.Unitize()) {
            X.PerpendicularTo(N.IsZero() ? ON_3dVector::ZAxis : N);
            X.Unitize();
        }
        const ON_3dVector Y = ON_CrossProduct(N, X);
        std::vector<ON_2dPoint> flat;
        for (int k : ring) flat.push_back(ON_2dPoint((out.v[size_t(k)] - F) * X, (out.v[size_t(k)] - F) * Y));
        std::vector<int> corner;
        std::vector<ON_2dPoint> inside;
        std::vector<int> innerIds;
        if (!N.IsZero() && insetPolygon(flat, w[f], corner, inside)) {
            for (const ON_2dPoint& q : inside) {
                innerIds.push_back(int(out.v.size()));
                out.v.push_back(F + q.x * X + q.y * Y);
            }
        } else {  // too wide for the face: the hole shrinks to near the centre
            ++clampedCount;
            corner.resize(ring.size());
            for (size_t k = 0; k < ring.size(); ++k) {
                corner[k] = int(k);
                innerIds.push_back(int(out.v.size()));
                out.v.push_back(out.v[size_t(ring[k])] + 0.95 * (F - out.v[size_t(ring[k])]));
            }
        }
        const size_t m = ring.size();
        for (size_t k = 0; k < m; ++k) {
            const std::vector<int> q = cleanFace({ring[k], ring[(k + 1) % m], innerIds[size_t(corner[(k + 1) % m])], innerIds[size_t(corner[k])]});
            if (q.empty()) continue;
            out.f.push_back(q);
            out.parent.push_back(pm.parent[f]);
        }
        if (openings) {
            std::vector<int> hole;
            for (int id : innerIds) {
                hole.push_back(int(openings->v.size()));
                openings->v.push_back(out.v[size_t(id)]);
            }
            openings->f.push_back(hole);
            openings->parent.push_back(pm.parent[f]);
        }
    }
    // The nodes: round each point, a side on each edge (through the point itself where the faces round it are open).
    for (size_t v = 0; v < nv; ++v) {
        if (a.faces[v].empty()) continue;
        bool closed = false;
        const std::vector<int> fan = fanAround(pm, int(v), a.faces[v], closed);
        if (fan.empty()) continue;
        std::vector<int> node;
        for (int f : fan) node.push_back(nearPoint(int(v), nextOf(pm.f[size_t(f)], int(v))));
        if (!closed) {
            node.push_back(nearPoint(int(v), prevOf(pm.f[size_t(fan.back())], int(v))));
            node.push_back(int(v));
        }
        node = cleanFace(node);
        if (node.size() < 3) continue;
        // As a fan of triangles: round a point at the middle of the node's corners, or (on an open edge) round the
        // mesh's point itself, so each triangle lies in the corner of its face. One polygon would be far from flat
        // where the faces meet at steep angles (a point on the ground with uprights and slopes), and cut wrongly.
        int centre = int(v);
        size_t sides = node.size() - 1;  // on an open edge: the last corner is the point
        if (closed) {
            ON_3dVector c(0, 0, 0);
            for (int k : node) c += ON_3dVector(out.v[size_t(k)]);
            centre = int(out.v.size());
            out.v.push_back(ON_3dPoint(c / double(node.size())));
            sides = node.size();
        }
        for (size_t k = 0; k < sides; ++k) {
            if (!closed && k + 1 == sides) break;
            out.f.push_back({node[k], node[(k + 1) % node.size()], centre});
            out.parent.push_back(pm.parent[size_t(fan[0])]);
        }
    }
    out.compact();
    if (clamped) *clamped = clampedCount;
    return out;
}

}  // namespace

PolyMesh frameFaces(const PolyMesh& in, double width, bool byRatio, PolyMesh* openings, int* clamped)
{
    return frameFaces(in, std::vector<double>{width}, byRatio, openings, clamped);
}

PolyMesh frameFaces(const PolyMesh& in, const std::vector<double>& widths, bool byRatio, PolyMesh* openings, int* clamped, FrameJoints joints)
{
    const PolyMesh pm = withParents(in);
    if (joints == FrameJoints::Node) return frameNodes(pm, widths, byRatio, openings, clamped);
    PolyMesh out;
    out.v = pm.v;
    if (openings) *openings = PolyMesh();
    int clampedCount = 0;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        const size_t n = c.size();
        const ON_3dPoint F = faceCentre(pm, int(f));
        const ON_3dVector N = faceNormalOf(pm, int(f));
        const double width = perItem(widths, f);
        std::vector<int> inner(n);
        std::vector<int> opening;
        for (size_t i = 0; i < n; ++i) {
            const ON_3dPoint& P = pm.v[size_t(c[i])];
            ON_3dPoint q;
            if (byRatio) q = P + std::clamp(width, 0.0, 1.0) * (F - P);
            else {
                ON_3dVector e0 = P - pm.v[size_t(c[(i + n - 1) % n])], e1 = pm.v[size_t(c[(i + 1) % n])] - P;
                e0.Unitize();
                e1.Unitize();
                ON_3dVector in0 = ON_CrossProduct(N, e0), in1 = ON_CrossProduct(N, e1);
                const double d = 1 + in0 * in1;
                ON_3dVector step = d > 1e-6 ? (in0 + in1) * (width / d) : (F - P);
                const double toCentre = P.DistanceTo(F), len = step.Length();
                if (N.IsZero() || len > 0.95 * toCentre) {
                    if (len > 1e-14) step *= 0.95 * toCentre / len;
                    ++clampedCount;
                }
                q = P + step;
            }
            inner[i] = int(out.v.size());
            out.v.push_back(q);
        }
        for (size_t i = 0; i < n; ++i) {
            out.f.push_back({c[i], c[(i + 1) % n], inner[(i + 1) % n], inner[i]});
            out.parent.push_back(pm.parent[f]);
        }
        if (openings) {
            std::vector<int> hole;
            for (size_t i = 0; i < n; ++i) {
                hole.push_back(int(openings->v.size()));
                openings->v.push_back(out.v[size_t(inner[i])]);
            }
            openings->f.push_back(hole);
            openings->parent.push_back(pm.parent[f]);
        }
    }
    if (clamped) *clamped = clampedCount;
    return out;
}

PolyMesh thicken(const PolyMesh& in, double distance, bool bothSides) { return thicken(in, std::vector<double>{distance}, bothSides); }

namespace {

// Card 39P: the faces turned to agree with their neighbours across every edge two faces share (each connected part
// keeps the way most of its area faces). Returns how many faces turned.
int agreeFaces(PolyMesh& pm)
{
    const PolyEdges e = polyEdges(pm);
    const size_t nf = pm.f.size();
    std::vector<int> part(nf, -1);
    std::vector<bool> turn(nf, false);
    int turned = 0;
    for (size_t seed = 0; seed < nf; ++seed) {
        if (part[seed] >= 0) continue;
        std::vector<int> faces{int(seed)}, stack{int(seed)};
        part[seed] = int(seed);
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            const std::vector<int>& c = pm.f[size_t(f)];
            for (size_t k = 0; k < c.size(); ++k) {
                const int edge = e.faceEdge[size_t(f)][k];
                if (edge < 0 || e.faces[size_t(edge)].size() != 2) continue;
                const int g = e.faces[size_t(edge)][0] == f ? e.faces[size_t(edge)][1] : e.faces[size_t(edge)][0];
                if (g == f || part[size_t(g)] >= 0) continue;
                // f runs a -> b along the edge (the way it will face); g agrees when it runs b -> a.
                int a = c[k], b = c[(k + 1) % c.size()];
                if (turn[size_t(f)]) std::swap(a, b);
                turn[size_t(g)] = nextOf(pm.f[size_t(g)], a) == b;
                part[size_t(g)] = int(seed);
                faces.push_back(g);
                stack.push_back(g);
            }
        }
        double kept = 0, flipped = 0;
        for (int f : faces) (turn[size_t(f)] ? flipped : kept) += faceAreaOf(pm, f);
        const bool swap = flipped > kept;
        for (int f : faces) {
            if (turn[size_t(f)] != swap) {
                std::reverse(pm.f[size_t(f)].begin(), pm.f[size_t(f)].end());
                ++turned;
            }
        }
    }
    return turned;
}

double signedVolume(const PolyMesh& pm)
{
    double v = 0;
    for (const std::vector<int>& f : pm.f)
        for (size_t i = 1; i + 1 < f.size(); ++i)
            v += ON_3dVector(pm.v[size_t(f[0])]) * ON_CrossProduct(ON_3dVector(pm.v[size_t(f[i])]), ON_3dVector(pm.v[size_t(f[i + 1])]));
    return v / 6;
}

// Whether segment p0-p1 passes through the inside of triangle a b c (not at its ends, not on the triangle's edges).
bool segmentThrough(const ON_3dPoint& p0, const ON_3dPoint& p1, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double eps)
{
    ON_3dVector n = ON_CrossProduct(b - a, c - a);
    if (!n.Unitize()) return false;
    const double d0 = n * (p0 - a), d1 = n * (p1 - a);
    if (std::abs(d0) <= eps || std::abs(d1) <= eps || (d0 > 0) == (d1 > 0)) return false;
    const ON_3dPoint q = p0 + (d0 / (d0 - d1)) * (p1 - p0);
    const ON_3dPoint t[3] = {a, b, c};
    for (int i = 0; i < 3; ++i) {
        ON_3dVector inward = ON_CrossProduct(n, t[(i + 1) % 3] - t[i]);
        if (!inward.Unitize() || inward * (q - t[i]) <= eps) return false;
    }
    return true;
}

// The faces of `pm` that pass through another face (each face cut into triangles as meshFromPoly cuts it), found
// through a grid of boxes. `only` (if not empty): a pair is looked at when either face is marked. `sameFace` (card
// 39R2): as the model check sees the mesh — quads cut from their first corner (as ON_Mesh splits them), and a face's
// own triangles looked at too (a bent face folded through itself).
std::vector<int> crossingFaces(const PolyMesh& pm, const std::vector<bool>& only, bool sameFace)
{
    struct T {
        int face;
        int i[3];
        ON_BoundingBox box;
    };
    std::vector<T> tris;
    ON_BoundingBox all;
    std::vector<ON_3dPoint> pts = pm.v;  // and the n-gons' centres (card 39S)
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        // Card 39R: cut as the mesh made of it will be (a fan from one corner pokes out of a face that is not convex).
        const std::vector<ON_3dPoint> corners = cornersOf(pm, c);
        bool centre = false;
        const auto cut = sameFace && c.size() == 4 ? std::vector<std::array<int, 3>>{{0, 1, 2}, {0, 2, 3}} : ngonTriangles(corners, &centre);
        const int mid = int(pts.size());
        if (centre) pts.push_back(faceCentre(pm, int(f)));
        auto at = [&](int k) { return k == int(c.size()) ? mid : c[size_t(k)]; };
        for (const auto& tri : cut) {
            T t{int(f), {at(tri[0]), at(tri[1]), at(tri[2])}, ON_BoundingBox()};
            for (int k : t.i) t.box.Set(pts[size_t(k)], t.box.IsValid());
            all.Union(t.box);
            tris.push_back(t);
        }
    }
    std::vector<int> hit;
    if (tris.empty()) return hit;
    const double eps = std::max(1e-9, 1e-7 * all.Diagonal().Length());
    double size = 0;
    for (const T& t : tris) size += t.box.Diagonal().Length();
    // Cells about a triangle's size, but no finer than a 50th of the whole (a few large faces among many small ones).
    const double cell = std::max({size / double(tris.size()), all.Diagonal().Length() / 50, eps * 100});
    auto key = [](long long x, long long y, long long z) { return (x * 73856093LL) ^ (y * 19349663LL) ^ (z * 83492791LL); };
    auto cellOf = [&](double v, double o) { return (long long)std::floor((v - o) / cell); };
    // The marked faces' triangles first; the others go only into cells a marked one is in.
    std::unordered_map<long long, std::vector<int>> grid;
    for (int pass = 0; pass < 2; ++pass)
        for (size_t t = 0; t < tris.size(); ++t) {
            const bool marked = only.empty() || only[size_t(tris[t].face)];
            if (marked != (pass == 0)) continue;
            const ON_BoundingBox& b = tris[t].box;
            for (long long x = cellOf(b.m_min.x, all.m_min.x); x <= cellOf(b.m_max.x, all.m_min.x); ++x)
                for (long long y = cellOf(b.m_min.y, all.m_min.y); y <= cellOf(b.m_max.y, all.m_min.y); ++y)
                    for (long long z = cellOf(b.m_min.z, all.m_min.z); z <= cellOf(b.m_max.z, all.m_min.z); ++z) {
                        if (pass == 0) grid[key(x, y, z)].push_back(int(t));
                        else if (const auto it = grid.find(key(x, y, z)); it != grid.end()) it->second.push_back(int(t));
                    }
        }
    std::vector<bool> crossed(pm.f.size(), false);
    std::set<std::pair<int, int>> tried;
    for (const auto& [k, list] : grid)
        for (size_t i = 0; i < list.size(); ++i)
            for (size_t j = i + 1; j < list.size(); ++j) {
                const T& a = tris[size_t(list[i])];
                const T& b = tris[size_t(list[j])];
                if (a.face == b.face && !sameFace) continue;
                if (!only.empty() && !only[size_t(a.face)] && !only[size_t(b.face)]) continue;
                if (crossed[size_t(a.face)] && crossed[size_t(b.face)]) continue;
                if (b.box.m_min.x > a.box.m_max.x + eps || b.box.m_max.x < a.box.m_min.x - eps || b.box.m_min.y > a.box.m_max.y + eps ||
                    b.box.m_max.y < a.box.m_min.y - eps || b.box.m_min.z > a.box.m_max.z + eps || b.box.m_max.z < a.box.m_min.z - eps)
                    continue;
                if (!tried.insert({std::min(list[i], list[j]), std::max(list[i], list[j])}).second) continue;
                const ON_3dPoint A[3] = {pts[size_t(a.i[0])], pts[size_t(a.i[1])], pts[size_t(a.i[2])]};
                const ON_3dPoint B[3] = {pts[size_t(b.i[0])], pts[size_t(b.i[1])], pts[size_t(b.i[2])]};
                bool cross = false;
                for (int s = 0; s < 3 && !cross; ++s)
                    cross = segmentThrough(A[s], A[(s + 1) % 3], B[0], B[1], B[2], eps) || segmentThrough(B[s], B[(s + 1) % 3], A[0], A[1], A[2], eps);
                if (cross) crossed[size_t(a.face)] = crossed[size_t(b.face)] = true;
            }
    for (size_t f = 0; f < crossed.size(); ++f)
        if (crossed[f]) hit.push_back(int(f));
    return hit;
}

}  // namespace

PolyMesh thicken(const PolyMesh& in, const std::vector<double>& distances, bool bothSides, ThickenReport* report)
{
    ThickenReport rep;
    PolyMesh pm = withParents(in);
    PolyMesh dirSource;  // card NODEGAP: the mesh without its degenerate faces, for the offset directions
    {
        const PolyEdges e = polyEdges(pm);
        for (const auto& fs : e.faces) rep.nonManifold += fs.size() > 2 ? 1 : 0;
    }
    // Card 39P: faces that disagree across an edge give that edge's points opposite normals, which cancel: the offset
    // there is next to nothing.
    rep.turned = agreeFaces(pm);
    // Card NODEGAP: degenerate faces (no area for their size: a corner repeated, three corners in a line, a sliver from
    // physics or remeshing) have no direction of their own; their noise of a normal turned the points' offset directions
    // sideways and the wall measured near 0 at any distance. They take no part in the directions, the checks and the wall
    // measure (they are still in the result, as flat as they were).
    std::vector<bool> degenerate(pm.f.size(), false);
    {
        PolyMesh solid;
        solid.v = pm.v;
        for (size_t f = 0; f < pm.f.size(); ++f) {
            const std::vector<ON_3dPoint> c = cornersOf(pm, pm.f[f]);
            double longest = 0;
            for (size_t i = 0; i < c.size(); ++i) longest = std::max(longest, c[i].DistanceTo(c[(i + 1) % c.size()]));
            const double area = newell(c).Length() / 2;
            degenerate[f] = c.size() < 3 || !(area > 1e-6 * longest * longest);
            if (degenerate[f]) ++rep.degenerate;
            else {
                solid.f.push_back(pm.f[f]);
                solid.parent.push_back(pm.parent[f]);
            }
        }
        if (rep.degenerate) dirSource = std::move(solid);
    }
    MeshOffsetDirections d = directions(rep.degenerate && !dirSource.f.empty() ? dirSource : pm);
    const size_t nv = pm.v.size();
    // Card NODEGAP (wd-2, wd-3: a framed mesh smoothed): where a small face folds right back onto its neighbour (a rim
    // turned over), the faces' normals at the point cancel and its direction came out lying in both faces: the wall
    // there was near 0 whatever the distance. Such a point (a face round it nearly square to its direction, or facing
    // away) takes the direction of the points round it instead, with no corner stretch.
    {
        std::vector<std::vector<int>> faceAt(nv);
        for (size_t f = 0; f < pm.f.size(); ++f)
            if (!degenerate[f])
                for (int c : pm.f[f]) faceAt[size_t(c)].push_back(int(f));
        std::vector<ON_3dVector> fn(pm.f.size());
        for (size_t f = 0; f < pm.f.size(); ++f) fn[f] = degenerate[f] ? ON_3dVector(0, 0, 0) : faceNormalOf(pm, int(f));
        std::vector<bool> folded(nv, false);
        for (size_t v = 0; v < nv; ++v)
            for (int f : faceAt[v])
                if (fn[size_t(f)] * d.normal[v] < 0.1) folded[v] = true;
        std::vector<ON_3dVector> fixedNormal = d.normal;
        for (size_t v = 0; v < nv; ++v) {
            if (!folded[v]) continue;
            ON_3dVector sum(0, 0, 0);
            for (int f : faceAt[v])
                for (int c : pm.f[size_t(f)])
                    if (!folded[size_t(c)]) sum += d.normal[size_t(c)];
            if (sum.Unitize()) {
                fixedNormal[v] = sum;
                d.scale[v] = 1;
                ++rep.refolded;
            }
        }
        d.normal = std::move(fixedNormal);
    }
    // Each point's offsets on the front (+) and back (-) layer along its normal, the plain distance; `mitre` is how
    // much of the extra length a fold's corner gets (so its faces move the full distance) is used, `share` how much of
    // the whole. Card 39R: a point whose faces would cross first loses the extra length, and only then moves less.
    std::vector<ON_3dVector> up(nv), down(nv);
    for (size_t v = 0; v < nv; ++v) {
        const double dv = perItem(distances, v);
        const double a = bothSides ? dv / 2 : dv, b = bothSides ? -dv / 2 : 0.0;
        up[v] = d.normal[v] * a;
        down[v] = d.normal[v] * b;
    }
    std::vector<double> share(nv, 1.0), mitre(nv, 1.0);
    PolyMesh out;
    out.v.resize(2 * nv);
    for (size_t f = 0; f < pm.f.size(); ++f) {
        out.f.push_back(pm.f[f]);
        out.parent.push_back(pm.parent[f]);
    }
    for (size_t f = 0; f < pm.f.size(); ++f) {
        std::vector<int> r;
        for (auto it = pm.f[f].rbegin(); it != pm.f[f].rend(); ++it) r.push_back(int(nv) + *it);
        out.f.push_back(r);
        out.parent.push_back(pm.parent[f]);
    }
    const PolyEdges e = polyEdges(pm);
    for (size_t i = 0; i < e.ends.size(); ++i) {
        if (e.faces[i].size() != 1) continue;
        const int f = e.faces[i][0];
        int a = e.ends[i].first, b = e.ends[i].second;
        if (nextOf(pm.f[size_t(f)], a) != b) std::swap(a, b);
        out.f.push_back({b, a, int(nv) + a, int(nv) + b});
        out.parent.push_back(pm.parent[size_t(f)]);
    }
    auto place = [&](double reach) {
        for (size_t v = 0; v < nv; ++v) {
            const double k = share[v] * reach * (1 + mitre[v] * (d.scale[v] - 1));
            out.v[v] = pm.v[v] + up[v] * k;
            out.v[nv + v] = pm.v[v] + down[v] * k;
        }
    };
    // Card 39P: at a sharp fold with narrow faces (Face Frames' bars), the full offset passes the faces' other edges: the
    // offset faces cross each other or turn inside out. The points of such faces move less, a step at a time. Looked at
    // with the offsets half as long again, so faces that would only just miss each other (walls of 0.05 where 1.7 was
    // asked) move back too.
    constexpr double kProbe = 1.5;
    if (pm.f.size() <= 200000) {
        place(kProbe);
        const size_t nfIn = pm.f.size();
        std::vector<ON_3dVector> normalIn(nfIn);
        for (size_t f = 0; f < nfIn; ++f) normalIn[f] = degenerate[f] ? ON_3dVector(0, 0, 0) : faceNormalOf(pm, int(f));
        std::vector<bool> look;  // empty: every face (the first round); then the faces round the points just moved
        for (int round = 0; round < 24; ++round) {
            std::vector<int> bad = crossingFaces(out, look);
            // Card NODEGAP: a degenerate face (either layer) says nothing about crossing.
            bad.erase(std::remove_if(bad.begin(), bad.end(), [&](int f) { return size_t(f) < 2 * nfIn && degenerate[size_t(f) % nfIn]; }), bad.end());
            // Offset faces turned round (against the face they came from).
            for (size_t f = 0; f < nfIn; ++f) {
                if (normalIn[f].IsZero()) continue;
                if (faceNormalOf(out, int(f)) * normalIn[f] < 0.05) bad.push_back(int(f));
                if (bothSides && faceNormalOf(out, int(nfIn + f)) * normalIn[f] > -0.05) bad.push_back(int(nfIn + f));
            }
            bool moved = false;
            std::vector<bool> touched(nv, false);
            for (int f : bad) {
                if (!bothSides && size_t(f) >= nfIn && size_t(f) < 2 * nfIn) continue;  // the mesh itself, not moved
                for (int c : out.f[size_t(f)]) {
                    const size_t v = size_t(c) % nv;
                    if (touched[v] || share[v] < 0.02) continue;
                    touched[v] = true;
                    if (mitre[v] > 0 && d.scale[v] > 1.01) mitre[v] = std::max(0.0, mitre[v] - 0.25);
                    else share[v] *= 0.75;
                    moved = true;
                }
            }
            if (!moved) break;
            place(kProbe);
            look.assign(out.f.size(), false);
            for (size_t f = 0; f < out.f.size(); ++f)
                for (int c : out.f[f])
                    if (touched[size_t(c) % nv]) look[f] = true;
        }
    }
    place(1.0);
    for (size_t v = 0; v < nv; ++v)
        if (share[v] < 1) {
            ++rep.shortened;
            rep.thinnest = std::min(rep.thinnest, share[v]);
        }
    // Card 39R: how thick the wall is left at each point: its offset's distance from each of its faces' planes.
    {
        std::vector<ON_3dVector> fn(pm.f.size());
        for (size_t f = 0; f < pm.f.size(); ++f) fn[f] = degenerate[f] ? ON_3dVector(0, 0, 0) : faceNormalOf(pm, int(f));
        const Around ar = around(pm, polyEdges(pm));
        std::vector<double> capped;  // card NODEGAP2: the walls of thin places where the offset was held back
        double least = ON_DBL_MAX;
        for (size_t v = 0; v < nv; ++v) {
            const double want = std::abs(perItem(distances, v));
            least = std::min(least, want);
            const ON_3dVector step = out.v[v] - out.v[nv + v];
            double wall = ON_DBL_MAX;
            for (int f : ar.faces[v])
                if (!fn[size_t(f)].IsZero()) wall = std::min(wall, std::abs(fn[size_t(f)] * step));
            if (wall == ON_DBL_MAX || wall >= 0.5 * want) continue;
            ++rep.thinPlaces;
            if (rep.thinPlaces == 1 || wall < rep.thinnestWall) {
                rep.thinnestWall = wall;
                rep.thinnestAt = pm.v[v];
            }
            // Card NODEGAP2: two kinds of thin place. Where the offset went its full length (share 1) the wall is thin
            // because the point's direction runs nearly along a face (a sharp fold): thin at any distance, in proportion.
            // Where the offset was held back so the faces would not cross, the wall is what the geometry leaves room for:
            // a smaller distance stays full there.
            if (share[v] >= 0.999) ++rep.foldThin;
            else capped.push_back(wall);
        }
        // The distance that keeps all but 1 in 100 points full where the geometry holds the wall back: twice the wall
        // left at the place that would then be the first over (a wall under half the distance counts as thin).
        if (!capped.empty() && least < ON_DBL_MAX) {
            std::sort(capped.begin(), capped.end());
            const size_t allowed = nv / 100;
            rep.suggestMax = capped.size() > allowed ? std::min(least, 2 * capped[allowed]) : least;
        }
    }
    // Every face facing out: the solid's signed volume positive (a negative distance, or an input facing in, turns it).
    if (signedVolume(out) < 0) out = flipFaces(out);
    if (report) *report = rep;
    return out;
}

PolyMesh stellate(const PolyMesh& in, double height) { return stellate(in, std::vector<double>{height}); }

PolyMesh stellate(const PolyMesh& in, const std::vector<double>& heights)
{
    const PolyMesh pm = withParents(in);
    PolyMesh out;
    out.v = pm.v;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const int apex = int(out.v.size());
        out.v.push_back(faceCentre(pm, int(f)) + faceNormalOf(pm, int(f)) * perItem(heights, f));
        const std::vector<int>& c = pm.f[f];
        for (size_t i = 0; i < c.size(); ++i) {
            out.f.push_back({c[i], c[(i + 1) % c.size()], apex});
            out.parent.push_back(pm.parent[f]);
        }
    }
    return out;
}

PolyMesh offsetPoly(const PolyMesh& in, double distance) { return offsetPoly(in, std::vector<double>{distance}); }

PolyMesh offsetPoly(const PolyMesh& in, const std::vector<double>& distances)
{
    PolyMesh out = withParents(in);
    const MeshOffsetDirections d = directions(out);
    for (size_t v = 0; v < out.v.size(); ++v) out.v[v] = out.v[v] + d.normal[v] * (d.scale[v] * perItem(distances, v));
    return out;
}

PolyMesh joinPoly(const std::vector<PolyMesh>& meshes)
{
    PolyMesh out;
    for (const PolyMesh& m0 : meshes) {
        const PolyMesh m = withParents(m0);
        const int base = int(out.v.size());
        out.v.insert(out.v.end(), m.v.begin(), m.v.end());
        for (size_t f = 0; f < m.f.size(); ++f) {
            std::vector<int> face = m.f[f];
            for (int& c : face) c += base;
            out.f.push_back(face);
            out.parent.push_back(m.parent[f]);
        }
    }
    return out;
}

PolyMesh weldPoints(const PolyMesh& in, double tolerance)
{
    const PolyMesh pm = withParents(in);
    PointGrid grid(tolerance);
    std::vector<int> map(pm.v.size());
    for (size_t v = 0; v < pm.v.size(); ++v) map[v] = grid.add(pm.v[v], tolerance);
    PolyMesh out;
    out.v = grid.points;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        std::vector<int> face;
        for (int c : pm.f[f]) face.push_back(map[size_t(c)]);
        face = cleanFace(std::move(face));
        if (face.empty()) continue;
        out.f.push_back(face);
        out.parent.push_back(pm.parent[f]);
    }
    out.compact();
    return out;
}

PolyMesh flipFaces(const PolyMesh& in)
{
    PolyMesh out = withParents(in);
    for (std::vector<int>& f : out.f) std::reverse(f.begin(), f.end());
    return out;
}

PolyMesh triangulatePoly(const PolyMesh& in)
{
    const PolyMesh pm = withParents(in);
    PolyMesh out;
    out.v = pm.v;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const std::vector<int>& c = pm.f[f];
        for (const auto& t : faceTriangles(cornersOf(pm, c))) {
            out.f.push_back({c[size_t(t[0])], c[size_t(t[1])], c[size_t(t[2])]});
            out.parent.push_back(pm.parent[f]);
        }
    }
    return out;
}

PolyMesh quadrangulatePoly(const PolyMesh& in, double angleDegrees)
{
    const PolyMesh pm = withParents(in);
    const PolyEdges e = polyEdges(pm);
    struct Pair {
        double angle;
        int f, g;
        std::vector<int> quad;
    };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < e.ends.size(); ++i) {
        if (e.faces[i].size() != 2) continue;
        const int f = e.faces[i][0], g = e.faces[i][1];
        if (pm.f[size_t(f)].size() != 3 || pm.f[size_t(g)].size() != 3) continue;
        int a = e.ends[i].first, b = e.ends[i].second;
        if (nextOf(pm.f[size_t(f)], a) != b) std::swap(a, b);
        if (nextOf(pm.f[size_t(g)], b) != a) continue;  // the two face different ways
        const int c = nextOf(pm.f[size_t(f)], b), d = nextOf(pm.f[size_t(g)], a);
        const ON_3dVector nf = faceNormalOf(pm, f), ng = faceNormalOf(pm, g);
        if (nf.IsZero() || ng.IsZero()) continue;
        const double ang = std::acos(std::clamp(nf * ng, -1.0, 1.0)) * 180.0 / ON_PI;
        if (ang > angleDegrees + 1e-9) continue;
        const std::vector<int> quad = {a, d, b, c};
        // Convex in the pair's plane: every corner turns the same way as the normal.
        ON_3dVector n = nf + ng;
        n.Unitize();
        bool convex = true;
        for (size_t k = 0; k < 4; ++k) {
            const ON_3dPoint& p0 = pm.v[size_t(quad[(k + 3) % 4])];
            const ON_3dPoint& p1 = pm.v[size_t(quad[k])];
            const ON_3dPoint& p2 = pm.v[size_t(quad[(k + 1) % 4])];
            if (ON_CrossProduct(p1 - p0, p2 - p1) * n <= 1e-12) convex = false;
        }
        if (!convex) continue;
        // How far the quad's corners are from right angles (degrees, averaged): a quad cut in two earlier comes back
        // before a skewed pair across two such quads.
        double skew = 0;
        for (size_t k = 0; k < 4; ++k) {
            ON_3dVector u = pm.v[size_t(quad[(k + 3) % 4])] - pm.v[size_t(quad[k])], w = pm.v[size_t(quad[(k + 1) % 4])] - pm.v[size_t(quad[k])];
            u.Unitize();
            w.Unitize();
            skew += std::abs(std::acos(std::clamp(u * w, -1.0, 1.0)) * 180.0 / ON_PI - 90.0) / 4;
        }
        pairs.push_back({ang + skew, f, g, quad});
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.angle < y.angle; });
    std::vector<int> partner(pm.f.size(), -1);
    std::vector<std::vector<int>> quadOf(pm.f.size());
    for (const Pair& p : pairs) {
        if (partner[size_t(p.f)] >= 0 || partner[size_t(p.g)] >= 0) continue;
        partner[size_t(p.f)] = p.g;
        partner[size_t(p.g)] = p.f;
        quadOf[size_t(std::min(p.f, p.g))] = p.quad;
    }
    PolyMesh out;
    out.v = pm.v;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        if (partner[f] < 0) out.f.push_back(pm.f[f]);
        else if (int(f) < partner[f]) out.f.push_back(quadOf[f]);
        else continue;
        out.parent.push_back(pm.parent[f]);
    }
    return out;
}

PolyMesh smoothPoly(const PolyMesh& in, double strength, int iterations, bool keepBorders)
{
    PolyMesh out = withParents(in);
    const PolyEdges e = polyEdges(out);
    const std::vector<bool> border = borderPoints(out, e);
    // A point's neighbours: the other ends of its edges; a border point's only along its open edges (so the border
    // keeps to its line).
    std::vector<std::vector<int>> nb(out.v.size());
    for (size_t i = 0; i < e.ends.size(); ++i) {
        const int a = e.ends[i].first, b = e.ends[i].second;
        if (!border[size_t(a)] || e.naked(int(i))) nb[size_t(a)].push_back(b);
        if (!border[size_t(b)] || e.naked(int(i))) nb[size_t(b)].push_back(a);
    }
    for (int it = 0; it < iterations; ++it) {
        std::vector<ON_3dPoint> next = out.v;
        for (size_t v = 0; v < out.v.size(); ++v) {
            if ((border[v] && keepBorders) || nb[v].empty()) continue;
            ON_3dVector sum(0, 0, 0);
            for (int o : nb[v]) sum += ON_3dVector(out.v[size_t(o)]);
            const ON_3dPoint avg(sum / double(nb[v].size()));
            next[v] = out.v[v] + strength * (avg - out.v[v]);
        }
        out.v = std::move(next);
    }
    return out;
}

std::vector<ON_3dVector> pointNormals(const PolyMesh& pm) { return directions(pm).normal; }

std::string faceText(const std::vector<int>& face)
{
    std::string s;
    for (size_t i = 0; i < face.size(); ++i) {
        if (i) s += ',';
        s += std::to_string(face[i]);
    }
    return s;
}

bool readFace(const std::string& text, std::vector<int>& face)
{
    face.clear();
    std::string t;
    for (char ch : text) {
        if (ch == ',' || ch == ';' || ch == '\t') t += ' ';
        else if (ch == '{' || ch == '}' || ch == '(' || ch == ')' || ch == '[' || ch == ']') t += ' ';
        else t += ch;
    }
    std::istringstream in(t);
    std::string w;
    while (in >> w) {
        char* end = nullptr;
        const long n = std::strtol(w.c_str(), &end, 10);
        if (!end || *end || n < 0) return false;
        face.push_back(int(n));
    }
    return face.size() >= 3;
}

PolyMesh polyFromPolylines(const std::vector<ON_Polyline>& polylines, double tolerance)
{
    PointGrid grid(tolerance);
    PolyMesh out;
    for (const ON_Polyline& pl : polylines) {
        std::vector<int> face;
        for (int i = 0; i < pl.Count(); ++i) face.push_back(grid.add(pl[i], tolerance));
        face = cleanFace(std::move(face));
        if (face.empty()) continue;
        out.f.push_back(face);
    }
    out.v = grid.points;
    out.resetParents();
    out.compact();
    return out;
}

}  // namespace dn
