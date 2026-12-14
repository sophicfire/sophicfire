// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card N-C of docs/commands/node_editor_gh.md: meshes from lines, bevels, lines without duplicates (MeshNets.h).
#include "core/MeshNets.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

namespace dn {

namespace {

// Points within `tol` of each other found through a grid of cells `tol` wide.
class PointGrid {
public:
    explicit PointGrid(double tol) : m_tol(std::max(tol, 1e-12)) {}
    // The index of a point already there within the tolerance, else adds `p` as `index` and returns it.
    int find(const ON_3dPoint& p, const std::vector<ON_3dPoint>& pts) const
    {
        const long long cx = cell(p.x), cy = cell(p.y), cz = cell(p.z);
        int best = -1;
        double bestD = m_tol;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = m_cells.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == m_cells.end()) continue;
                    for (int i : it->second) {
                        const double d = pts[size_t(i)].DistanceTo(p);
                        if (d <= bestD) bestD = d, best = i;
                    }
                }
        return best;
    }
    void add(const ON_3dPoint& p, int index) { m_cells[key(cell(p.x), cell(p.y), cell(p.z))].push_back(index); }
    // Every point there within the tolerance of `p`.
    std::vector<int> near(const ON_3dPoint& p, const std::vector<ON_3dPoint>& pts) const
    {
        std::vector<int> out;
        const long long cx = cell(p.x), cy = cell(p.y), cz = cell(p.z);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = m_cells.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == m_cells.end()) continue;
                    for (int i : it->second)
                        if (pts[size_t(i)].DistanceTo(p) <= m_tol) out.push_back(i);
                }
        return out;
    }

private:
    long long cell(double x) const { return (long long)std::floor(x / m_tol); }
    static unsigned long long key(long long x, long long y, long long z)
    {
        return (unsigned long long)(x * 73856093LL) ^ (unsigned long long)(y * 19349663LL) ^ (unsigned long long)(z * 83492791LL);
    }
    double m_tol;
    std::unordered_map<unsigned long long, std::vector<int>> m_cells;
};

int weld(const ON_3dPoint& p, std::vector<ON_3dPoint>& pts, PointGrid& grid)
{
    const int i = grid.find(p, pts);
    if (i >= 0) return i;
    pts.push_back(p);
    grid.add(p, int(pts.size()) - 1);
    return int(pts.size()) - 1;
}

ON_3dVector newell(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint& a = pts[i];
        const ON_3dPoint& b = pts[(i + 1) % pts.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

}  // namespace

LineMeshResult meshFromLines(const std::vector<ON_Line>& lines, double tolerance, int maxSides)
{
    LineMeshResult r;
    std::vector<ON_3dPoint> pts;
    PointGrid grid(tolerance);
    std::set<std::pair<int, int>> edges;
    for (const ON_Line& l : lines) {
        if (!l.from.IsValid() || !l.to.IsValid()) continue;
        const int a = weld(l.from, pts, grid), b = weld(l.to, pts, grid);
        if (a == b) continue;
        edges.insert({std::min(a, b), std::max(a, b)});
    }
    const size_t n = pts.size();
    std::vector<std::set<int>> nb(n);
    for (const auto& [a, b] : edges) nb[size_t(a)].insert(b), nb[size_t(b)].insert(a);
    // Lines hanging by one end are no part of any loop: take them away until none is left.
    {
        std::queue<int> q;
        for (size_t v = 0; v < n; ++v)
            if (nb[v].size() == 1) q.push(int(v));
        while (!q.empty()) {
            const int v = q.front();
            q.pop();
            if (nb[size_t(v)].size() != 1) continue;
            const int w = *nb[size_t(v)].begin();
            nb[size_t(v)].clear();
            nb[size_t(w)].erase(v);
            ++r.dangling;
            if (nb[size_t(w)].size() == 1) q.push(w);
        }
    }
    // Each point's normal: the direction its neighbours spread least in (fitted plane); none for a point on a straight run.
    std::vector<ON_3dVector> normal(n, ON_3dVector::ZeroVector);
    for (size_t v = 0; v < n; ++v) {
        if (nb[v].size() < 2) continue;
        ON_3dPoint c = pts[v];
        for (int w : nb[v]) c += pts[size_t(w)];
        c /= double(nb[v].size() + 1);
        double A = 0, B = 0, C = 0, D = 0, E = 0, F = 0;
        auto add = [&](const ON_3dPoint& p) {
            const ON_3dVector d = p - c;
            A += d.x * d.x, B += d.y * d.y, C += d.z * d.z, D += d.x * d.y, E += d.y * d.z, F += d.x * d.z;
        };
        add(pts[v]);
        for (int w : nb[v]) add(pts[size_t(w)]);
        double e[3];
        ON_3dVector ev[3];
        if (!ON_Sym3x3EigenSolver(A, B, C, D, E, F, &e[0], ev[0], &e[1], ev[1], &e[2], ev[2])) continue;
        int lo = 0, hi = 0;
        for (int i = 1; i < 3; ++i) {
            if (e[i] < e[lo]) lo = i;
            if (e[i] > e[hi]) hi = i;
        }
        if (lo == hi) continue;
        const int mid = 3 - lo - hi;
        if (e[mid] <= 1e-12 * std::max(e[hi], 1e-300)) continue;  // a straight run: no plane
        ON_3dVector nv = ev[lo];
        if (nv.Unitize()) normal[v] = nv;
    }
    // Make the normals agree across the network (breadth first from a point whose normal points up where it can), and
    // give points on straight runs their neighbours' normal.
    std::vector<char> oriented(n, 0);
    for (size_t s = 0; s < n; ++s) {
        if (oriented[s] || normal[s].IsZero()) continue;
        if (normal[s].z < 0) normal[s] = -normal[s];
        oriented[s] = 1;
        std::queue<int> q;
        q.push(int(s));
        while (!q.empty()) {
            const int v = q.front();
            q.pop();
            for (int w : nb[size_t(v)]) {
                if (oriented[size_t(w)]) continue;
                if (normal[size_t(w)].IsZero()) normal[size_t(w)] = normal[size_t(v)];
                else if (normal[size_t(w)] * normal[size_t(v)] < 0) normal[size_t(w)] = -normal[size_t(w)];
                oriented[size_t(w)] = 1;
                q.push(w);
            }
        }
    }
    // Round each point, its neighbours in turn counter-clockwise about its normal.
    std::vector<std::vector<int>> ring(n);
    for (size_t v = 0; v < n; ++v) {
        if (nb[v].size() < 2 || normal[v].IsZero()) continue;
        const ON_3dVector N = normal[v];
        ON_3dVector x = pts[size_t(*nb[v].begin())] - pts[v];
        x = x - (x * N) * N;
        if (!x.Unitize()) x = N.Perpendicular(N), x.Unitize();
        const ON_3dVector y = ON_CrossProduct(N, x);
        std::vector<std::pair<double, int>> a;
        for (int w : nb[v]) {
            const ON_3dVector d = pts[size_t(w)] - pts[v];
            a.push_back({std::atan2(d * y, d * x), w});
        }
        std::sort(a.begin(), a.end());
        for (const auto& [ang, w] : a) ring[v].push_back(w);
    }
    // Every directed line once: the loop on its left, taking at each point the neighbour just before the one it came
    // from (the sharpest turn left).
    std::set<std::pair<int, int>> used;
    for (size_t v0 = 0; v0 < n; ++v0)
        for (int w0 : ring[v0]) {
            if (used.count({int(v0), w0})) continue;
            std::vector<int> loop;
            int u = int(v0), v = w0;
            bool ok = true;
            used.insert({u, v});
            loop.push_back(u);
            for (size_t steps = 0;; ++steps) {
                if (v == int(v0)) break;
                const std::vector<int>& rv = ring[size_t(v)];
                const auto it = std::find(rv.begin(), rv.end(), u);
                if (it == rv.end() || steps > 100000) {
                    ok = false;
                    break;
                }
                const size_t pos = size_t(it - rv.begin());
                const int w = rv[(pos + rv.size() - 1) % rv.size()];
                loop.push_back(v);
                if (used.count({v, w})) {
                    ok = false;
                    break;
                }
                used.insert({v, w});
                u = v, v = w;
            }
            if (!ok || loop.size() < 3) continue;
            std::vector<ON_3dPoint> lp;
            ON_3dVector sumN(0, 0, 0);
            for (int i : loop) lp.push_back(pts[size_t(i)]), sumN += normal[size_t(i)];
            const std::set<int> distinct(loop.begin(), loop.end());
            if (int(loop.size()) > maxSides || distinct.size() != loop.size() || newell(lp) * sumN <= 0) {
                ++r.dropped;
                continue;
            }
            r.mesh.f.push_back(loop);
        }
    r.mesh.v = pts;
    r.mesh.resetParents();
    r.mesh.compact();
    for (const auto& f : r.mesh.f) {
        ON_Polyline pl;
        for (int i : f) pl.Append(r.mesh.v[size_t(i)]);
        pl.Append(r.mesh.v[size_t(f[0])]);
        r.loops.push_back(pl);
    }
    return r;
}

namespace {

// Corners of a mesh by point: for point v, which face and corner index has the previous point `prev`.
struct Corners {
    std::map<std::pair<int, int>, std::pair<int, int>> byPrev;  // (v, prev) -> (face, corner)
    std::map<std::pair<int, int>, std::pair<int, int>> byNext;  // (v, next) -> (face, corner)
    std::vector<std::vector<std::pair<int, int>>> at;           // per point: its corners
};

Corners cornersOf(const PolyMesh& pm)
{
    Corners c;
    c.at.resize(pm.v.size());
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        const size_t k = F.size();
        for (size_t i = 0; i < k; ++i) {
            const int v = F[i], p = F[(i + k - 1) % k], nx = F[(i + 1) % k];
            c.byPrev[{v, p}] = {int(f), int(i)};
            c.byNext[{v, nx}] = {int(f), int(i)};
            c.at[size_t(v)].push_back({int(f), int(i)});
        }
    }
    return c;
}

// The corners round point v in turn (clockwise seen from the faces' front), starting on the open edge when there is one.
// `open` says whether the run starts on an open edge (and so does not close round).
std::vector<std::vector<std::pair<int, int>>> cornerRuns(const PolyMesh& pm, const Corners& c, int v, std::vector<bool>& open)
{
    std::vector<std::vector<std::pair<int, int>>> runs;
    std::set<std::pair<int, int>> seen;
    auto prevOf = [&](std::pair<int, int> fc) {
        const auto& F = pm.f[size_t(fc.first)];
        return F[(size_t(fc.second) + F.size() - 1) % F.size()];
    };
    auto nextOf = [&](std::pair<int, int> fc) {
        const auto& F = pm.f[size_t(fc.first)];
        return F[(size_t(fc.second) + 1) % F.size()];
    };
    auto runFrom = [&](std::pair<int, int> start, bool isOpen) {
        std::vector<std::pair<int, int>> run;
        std::pair<int, int> cur = start;
        for (size_t guard = 0; guard < 10000; ++guard) {
            if (seen.count(cur)) break;
            seen.insert(cur);
            run.push_back(cur);
            const auto it = c.byPrev.find({v, nextOf(cur)});
            if (it == c.byPrev.end()) break;
            cur = it->second;
        }
        runs.push_back(run);
        open.push_back(isOpen);
    };
    // Runs that start on an open edge: the edge to the previous point has no face the other way.
    for (const auto& fc : c.at[size_t(v)])
        if (!seen.count(fc) && !c.byNext.count({v, prevOf(fc)})) runFrom(fc, true);
    for (const auto& fc : c.at[size_t(v)])
        if (!seen.count(fc)) runFrom(fc, false);
    return runs;
}

}  // namespace

PolyMesh bevelPoints(const PolyMesh& pm, double amount)
{
    PolyMesh out;
    out.v = pm.v;
    std::map<std::pair<int, int>, int> cut;  // (v, w): the point `amount` of the way from v to w
    auto P = [&](int v, int w) {
        const auto it = cut.find({v, w});
        if (it != cut.end()) return it->second;
        out.v.push_back(pm.v[size_t(v)] + amount * (pm.v[size_t(w)] - pm.v[size_t(v)]));
        return cut[{v, w}] = int(out.v.size()) - 1;
    };
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        const size_t k = F.size();
        std::vector<int> face;
        for (size_t i = 0; i < k; ++i) {
            face.push_back(P(F[i], F[(i + k - 1) % k]));
            face.push_back(P(F[i], F[(i + 1) % k]));
        }
        out.f.push_back(face);
        out.parent.push_back(f < pm.parent.size() ? pm.parent[f] : int(f));
    }
    const Corners c = cornersOf(pm);
    for (size_t v = 0; v < pm.v.size(); ++v) {
        std::vector<bool> open;
        const auto runs = cornerRuns(pm, c, int(v), open);
        for (size_t r = 0; r < runs.size(); ++r) {
            std::vector<int> face;
            if (open[r]) {
                const auto& F = pm.f[size_t(runs[r][0].first)];
                face.push_back(P(int(v), F[(size_t(runs[r][0].second) + F.size() - 1) % F.size()]));
            }
            for (const auto& fc : runs[r]) {
                const auto& F = pm.f[size_t(fc.first)];
                face.push_back(P(int(v), F[(size_t(fc.second) + 1) % F.size()]));
            }
            if (open[r]) face.push_back(int(v));
            if (face.size() < 3) continue;
            std::reverse(face.begin(), face.end());
            out.f.push_back(face);
            out.parent.push_back(-1);
        }
    }
    out.compact();
    return out;
}

PolyMesh bevelEdges(const PolyMesh& pm, double amount)
{
    PolyMesh out;
    out.v = pm.v;
    std::vector<std::vector<int>> Q(pm.f.size());
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const ON_3dPoint centre = faceCentre(pm, int(f));
        for (int v : pm.f[f]) {
            Q[f].push_back(int(out.v.size()));
            out.v.push_back(pm.v[size_t(v)] + amount * (centre - pm.v[size_t(v)]));
        }
        out.f.push_back(Q[f]);
        out.parent.push_back(f < pm.parent.size() ? pm.parent[f] : int(f));
    }
    const Corners c = cornersOf(pm);
    // A strip along every edge: between the two shrunk faces, or between the edge itself and its one face.
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& F = pm.f[f];
        const size_t k = F.size();
        for (size_t i = 0; i < k; ++i) {
            const int a = F[i], b = F[(i + 1) % k];
            const auto other = c.byNext.find({b, a});  // the face going b -> a
            if (other == c.byNext.end()) {
                out.f.push_back({a, b, Q[f][(i + 1) % k], Q[f][i]});
                out.parent.push_back(-1);
                continue;
            }
            const int g = other->second.first;
            if (g < int(f)) continue;  // made from the other face already
            if (g == int(f)) continue;
            const int gb = other->second.second;                                      // b in g
            const int ga = int((size_t(gb) + 1) % pm.f[size_t(g)].size());           // a in g
            out.f.push_back({Q[size_t(g)][size_t(ga)], Q[size_t(g)][size_t(gb)], Q[f][(i + 1) % k], Q[f][i]});
            out.parent.push_back(-1);
        }
    }
    for (size_t v = 0; v < pm.v.size(); ++v) {
        std::vector<bool> open;
        const auto runs = cornerRuns(pm, c, int(v), open);
        for (size_t r = 0; r < runs.size(); ++r) {
            std::vector<int> face;
            for (const auto& fc : runs[r]) face.push_back(Q[size_t(fc.first)][size_t(fc.second)]);
            if (open[r]) face.push_back(int(v));
            if (face.size() < 3) continue;
            std::reverse(face.begin(), face.end());
            out.f.push_back(face);
            out.parent.push_back(-1);
        }
    }
    out.compact();
    return out;
}

std::vector<int> uniqueLines(const std::vector<ON_Line>& lines, double tolerance)
{
    std::vector<int> kept;
    std::vector<ON_3dPoint> mids;  // the kept lines' middles (a duplicate's middle lies within the tolerance of its own)
    PointGrid grid(std::max(tolerance, 1e-12));
    for (size_t i = 0; i < lines.size(); ++i) {
        const ON_Line& l = lines[i];
        const ON_3dPoint m = 0.5 * (l.from + l.to);
        bool dup = false;
        for (int q : grid.near(m, mids)) {
            const ON_Line& o = lines[size_t(kept[size_t(q)])];
            if ((o.from.DistanceTo(l.from) <= tolerance && o.to.DistanceTo(l.to) <= tolerance) ||
                (o.from.DistanceTo(l.to) <= tolerance && o.to.DistanceTo(l.from) <= tolerance)) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        kept.push_back(int(i));
        mids.push_back(m);
        grid.add(m, int(mids.size()) - 1);
    }
    return kept;
}

}  // namespace dn
