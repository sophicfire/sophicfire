// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card SDF-CONV: an SDF object made a clean SubD. See SdfSubD.h.
#include "core/SdfSubD.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

#include "core/CageTopology.h"
#include "core/Interrupt.h"
#include "core/QuadRemesh.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDRegions.h"
#include "core/SubDShape.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

using Clock = std::chrono::steady_clock;
double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

ON_3dPoint onSegment(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b)
{
    const ON_3dVector ab = b - a;
    const double l2 = ab * ab;
    return l2 > 0 ? a + ab * std::clamp(((p - a) * ab) / l2, 0.0, 1.0) : a;
}

// The true sharp edges of the surface: segments of the exact mesh's creases, numbered by line (a run between corners),
// and their corners.
struct SharpLines {
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> seg;
    std::vector<int> line;              // per segment
    std::vector<ON_3dPoint> corners;
    std::vector<std::vector<ON_3dVector>> cornerDirs;  // per corner: the ways its lines leave it
    std::vector<std::vector<ON_3dPoint>> poly;  // per line: its points in order
    std::vector<std::array<int, 2>> ends;       // per line: the corners it runs between (-1: none, a loop or a loose end)
    int genus = -1;                     // of the welded surface
    // The nearest point of the lines (only of line `only` when >= 0); `which` gets its line.
    ON_3dPoint nearest(const ON_3dPoint& p, int only = -1, int* which = nullptr, double* dist = nullptr) const
    {
        ON_3dPoint best = p;
        double bd = 1e300;
        int bl = -1;
        for (size_t i = 0; i < seg.size(); ++i) {
            if (only >= 0 && line[i] != only) continue;
            const ON_3dPoint q = onSegment(p, seg[i].first, seg[i].second);
            if (const double d = p.DistanceToSquared(q); d < bd) bd = d, best = q, bl = line[i];
        }
        if (which) *which = bl;
        if (dist) *dist = bd < 1e299 ? std::sqrt(bd) : 1e300;
        return best;
    }
};

SharpLines sharpLines(const ON_Mesh& m, const std::vector<int>& source, double hardAngle)
{
    SharpLines out;
    const ON_BoundingBox box = m.BoundingBox();
    const double q = 1e-9 * std::max(box.Diagonal().Length(), 1e-12);
    std::map<std::array<long long, 3>, int> ids;
    std::vector<int> id(size_t(m.VertexCount()));
    std::vector<ON_3dPoint> P;
    for (int v = 0; v < m.VertexCount(); ++v) {
        const ON_3dPoint p = m.Vertex(v);
        const std::array<long long, 3> k{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        auto it = ids.find(k);
        if (it == ids.end()) it = ids.emplace(k, int(P.size())).first, P.push_back(p);
        id[size_t(v)] = it->second;
    }
    std::vector<std::array<int, 3>> T;
    std::vector<int> src;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const int s = size_t(f) < source.size() ? source[size_t(f)] : 0;
        T.push_back({id[size_t(mf.vi[0])], id[size_t(mf.vi[1])], id[size_t(mf.vi[2])]}), src.push_back(s);
        if (mf.IsQuad()) T.push_back({id[size_t(mf.vi[0])], id[size_t(mf.vi[2])], id[size_t(mf.vi[3])]}), src.push_back(s);
    }
    std::vector<ON_3dVector> fn(T.size());
    std::map<std::pair<int, int>, std::vector<int>> ef;
    for (size_t t = 0; t < T.size(); ++t) {
        fn[t] = ON_CrossProduct(P[size_t(T[t][1])] - P[size_t(T[t][0])], P[size_t(T[t][2])] - P[size_t(T[t][0])]);
        fn[t].Unitize();
        for (int k = 0; k < 3; ++k) {
            const int a = T[t][size_t(k)], b = T[t][size_t((k + 1) % 3)];
            if (a != b) ef[{std::min(a, b), std::max(a, b)}].push_back(int(t));
        }
    }
    {
        std::set<int> used;
        for (const auto& t : T)
            for (int v : t) used.insert(v);
        const int chi = int(used.size()) - int(ef.size()) + int(T.size());
        out.genus = (2 - chi) / 2;
    }
    const double cosHard = std::cos(hardAngle * ON_PI / 180);
    std::map<int, std::vector<int>> nb;
    for (const auto& [e, fs] : ef) {
        if (fs.size() != 2) continue;
        const int a = fs[0], b = fs[1];
        if (src[size_t(a)] < 0 && src[size_t(b)] < 0) continue;  // a patch's own noise
        if (fn[size_t(a)].Length() == 0 || fn[size_t(b)].Length() == 0) continue;
        if (fn[size_t(a)] * fn[size_t(b)] >= cosHard) continue;
        nb[e.first].push_back(e.second);
        nb[e.second].push_back(e.first);
    }
    // Corners: points with other than two crease edges, or where a line turns more than 35 degrees.
    std::set<int> corner;
    for (const auto& [v, ns] : nb) {
        if (ns.size() != 2) {
            if (ns.size() >= 3) corner.insert(v);
            continue;
        }
        ON_3dVector d0 = P[size_t(v)] - P[size_t(ns[0])], d1 = P[size_t(ns[1])] - P[size_t(v)];
        if (d0.Unitize() && d1.Unitize() && d0 * d1 < std::cos(35 * ON_PI / 180)) corner.insert(v);
    }
    // Lines: walk from corners (and round loops without one).
    std::set<std::pair<int, int>> done;
    std::map<int, int> cornerIndex;
    for (int c : corner) cornerIndex.emplace(c, int(cornerIndex.size()));
    int lines = 0;
    auto walk = [&](int from, int next) {
        int a = from, b = next;
        out.poly.push_back({P[size_t(a)]});
        out.ends.push_back({corner.count(a) ? cornerIndex[a] : -1, -1});
        while (true) {
            const auto k = std::make_pair(std::min(a, b), std::max(a, b));
            if (!done.insert(k).second) break;
            out.seg.push_back({P[size_t(a)], P[size_t(b)]});
            out.line.push_back(lines);
            out.poly.back().push_back(P[size_t(b)]);
            if (corner.count(b)) {
                out.ends.back()[1] = cornerIndex[b];
                break;
            }
            const auto& ns = nb[b];
            int c = -1;
            for (int x : ns)
                if (x != a) c = x;
            if (c < 0 || ns.size() != 2) break;
            a = b, b = c;
        }
        ++lines;
    };
    for (int c : corner)
        for (int n : nb[c])
            if (!done.count({std::min(c, n), std::max(c, n)})) walk(c, n);
    for (const auto& [v, ns] : nb)
        for (int n : ns)
            if (!done.count({std::min(v, n), std::max(v, n)})) walk(v, n);
    for (int c : corner) {
        out.corners.push_back(P[size_t(c)]);
        std::vector<ON_3dVector> dirs;
        for (int n : nb[c]) {
            ON_3dVector d = P[size_t(n)] - P[size_t(c)];
            if (d.Unitize()) dirs.push_back(d);
        }
        out.cornerDirs.push_back(dirs);
    }
    return out;
}

// Card SDF-BAND: the blend bands of the surface (the exact mesh's patches, source -1) and their border lines (where a
// patch meets a part's exact piece), each border one line per (band, part) run, in order.
struct Bands {
    std::vector<Triangle3> tris;      // every triangle of the surface (quads cut in two)
    std::vector<char> band;           // per triangle: in a band
    std::vector<int> bandOf;          // per triangle: its band (-1 when not in one)
    std::vector<std::vector<ON_3dPoint>> borders;  // border lines
    std::vector<int> borderBand, borderPart;       // per border line: its band, the part on the other side
    int count = 0;                    // bands
    double area = 0;                  // of the bands
};

Bands bandsOf(const ON_Mesh& m, const std::vector<int>& source)
{
    Bands out;
    const ON_BoundingBox box = m.BoundingBox();
    const double q = 1e-9 * std::max(box.Diagonal().Length(), 1e-12);
    std::map<std::array<long long, 3>, int> ids;
    std::vector<int> id(size_t(m.VertexCount()));
    std::vector<ON_3dPoint> P;
    for (int v = 0; v < m.VertexCount(); ++v) {
        const ON_3dPoint p = m.Vertex(v);
        const std::array<long long, 3> k{std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        auto it = ids.find(k);
        if (it == ids.end()) it = ids.emplace(k, int(P.size())).first, P.push_back(p);
        id[size_t(v)] = it->second;
    }
    std::vector<std::array<int, 3>> T;
    std::vector<int> src;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const int s = size_t(f) < source.size() ? source[size_t(f)] : 0;
        T.push_back({id[size_t(mf.vi[0])], id[size_t(mf.vi[1])], id[size_t(mf.vi[2])]}), src.push_back(s);
        if (mf.IsQuad()) T.push_back({id[size_t(mf.vi[0])], id[size_t(mf.vi[2])], id[size_t(mf.vi[3])]}), src.push_back(s);
    }
    out.tris.reserve(T.size());
    for (const auto& t : T) out.tris.push_back({P[size_t(t[0])], P[size_t(t[1])], P[size_t(t[2])]});
    out.band.assign(T.size(), 0);
    out.bandOf.assign(T.size(), -1);
    if (source.empty()) return out;
    std::map<std::pair<int, int>, std::vector<int>> ef;
    for (size_t t = 0; t < T.size(); ++t) {
        out.band[t] = src[t] < 0;
        for (int k = 0; k < 3; ++k) {
            const int a = T[t][size_t(k)], b = T[t][size_t((k + 1) % 3)];
            if (a != b) ef[{std::min(a, b), std::max(a, b)}].push_back(int(t));
        }
    }
    // Bands: the band triangles joined across their edges.
    for (size_t t0 = 0; t0 < T.size(); ++t0) {
        if (!out.band[t0] || out.bandOf[t0] >= 0) continue;
        std::vector<int> stack{int(t0)};
        out.bandOf[t0] = out.count;
        while (!stack.empty()) {
            const int t = stack.back();
            stack.pop_back();
            for (int k = 0; k < 3; ++k) {
                const int a = T[size_t(t)][size_t(k)], b = T[size_t(t)][size_t((k + 1) % 3)];
                for (int u : ef[{std::min(a, b), std::max(a, b)}])
                    if (out.band[size_t(u)] && out.bandOf[size_t(u)] < 0) out.bandOf[size_t(u)] = out.count, stack.push_back(u);
            }
        }
        ++out.count;
    }
    for (size_t t = 0; t < T.size(); ++t)
        if (out.band[t]) out.area += 0.5 * ON_CrossProduct(out.tris[t][1] - out.tris[t][0], out.tris[t][2] - out.tris[t][0]).Length();
    // Border edges, grouped by (band, part); chained into lines.
    std::map<std::pair<int, int>, std::map<int, std::vector<int>>> nb;  // (band, part) -> point -> neighbours
    for (const auto& [e, fs] : ef) {
        if (fs.size() != 2) continue;
        const int a = fs[0], b = fs[1];
        if (out.band[size_t(a)] == out.band[size_t(b)]) continue;
        const int bt = out.band[size_t(a)] ? a : b, pt = out.band[size_t(a)] ? b : a;
        auto& g = nb[{out.bandOf[size_t(bt)], src[size_t(pt)]}];
        g[e.first].push_back(e.second);
        g[e.second].push_back(e.first);
    }
    for (auto& [key, g] : nb) {
        std::set<std::pair<int, int>> done;
        auto walk = [&](int from, int next) {
            std::vector<ON_3dPoint> line{P[size_t(from)]};
            int a = from, b = next;
            while (true) {
                if (!done.insert({std::min(a, b), std::max(a, b)}).second) break;
                line.push_back(P[size_t(b)]);
                const auto& ns = g[b];
                if (ns.size() != 2) break;
                const int c = ns[0] == a ? ns[1] : ns[0];
                a = b, b = c;
            }
            if (line.size() >= 2) {
                out.borders.push_back(std::move(line));
                out.borderBand.push_back(key.first);
                out.borderPart.push_back(key.second);
            }
        };
        for (const auto& [v, ns] : g)  // open runs from their ends first
            if (ns.size() != 2)
                for (int w : ns)
                    if (!done.count({std::min(v, w), std::max(v, w)})) walk(v, w);
        for (const auto& [v, ns] : g)
            for (int w : ns)
                if (!done.count({std::min(v, w), std::max(v, w)})) walk(v, w);
    }
    return out;
}

struct Net {
    std::vector<ON_3dPoint> pts;
    std::vector<std::vector<int>> faces;
    std::set<std::pair<int, int>> creases;
    std::set<int> corners;
    std::vector<std::vector<int>> nb, vf;
    void links()
    {
        nb.assign(pts.size(), {});
        vf.assign(pts.size(), {});
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& F = faces[f];
            for (size_t k = 0; k < F.size(); ++k) {
                const int a = F[k], b = F[(k + 1) % F.size()];
                nb[size_t(a)].push_back(b), nb[size_t(b)].push_back(a);
                vf[size_t(a)].push_back(int(f));
            }
        }
        for (auto& v : nb) {
            std::sort(v.begin(), v.end());
            v.erase(std::unique(v.begin(), v.end()), v.end());
        }
    }
    bool crease(int a, int b) const { return creases.count({std::min(a, b), std::max(a, b)}) != 0; }
    int creaseCount(int v) const
    {
        int n = 0;
        for (int w : nb[size_t(v)]) n += crease(v, w);
        return n;
    }
    int genus() const
    {
        std::set<std::pair<int, int>> e;
        std::set<int> used;
        for (const auto& F : faces)
            for (size_t k = 0; k < F.size(); ++k) {
                const int a = F[k], b = F[(k + 1) % F.size()];
                e.insert({std::min(a, b), std::max(a, b)});
                used.insert(a);
            }
        return (2 - (int(used.size()) - int(e.size()) + int(faces.size()))) / 2;
    }
};

// Card SDF-BAND: points with two edges only (a fold QuadRemesh leaves where a sharp line runs into a blend, or on a crease
// by a corner) taken out: their two quads become one. Gives how many.
int dissolveTwos(Net& n)
{
    int done = 0;
    for (int pass = 0; pass < 4; ++pass) {
        n.links();
        std::vector<char> dead(n.faces.size(), 0);
        std::vector<std::vector<int>> add;
        std::set<int> touched;
        int now = 0;
        for (size_t v = 0; v < n.pts.size(); ++v) {
            if (n.nb[v].size() != 2 || n.vf[v].size() != 2 || n.corners.count(int(v)) || n.creaseCount(int(v)) > 0) continue;
            const int f0 = n.vf[v][0], f1 = n.vf[v][1];
            if (dead[size_t(f0)] || dead[size_t(f1)] || n.faces[size_t(f0)].size() != 4 || n.faces[size_t(f1)].size() != 4) continue;
            auto from = [&](int f) {  // the face's loop starting at v
                std::vector<int> F = n.faces[size_t(f)];
                std::rotate(F.begin(), std::find(F.begin(), F.end(), int(v)), F.end());
                return F;
            };
            const std::vector<int> a = from(f0), b = from(f1);  // a = v, p, x, q ; b = v, q, y, p
            if (a[1] != b[3] || a[3] != b[1] || a[2] == b[2]) continue;
            bool clash = false;
            for (int w : {a[1], a[2], a[3], b[2]}) clash = clash || touched.count(w);
            if (clash) continue;
            dead[size_t(f0)] = dead[size_t(f1)] = 1;
            add.push_back({a[1], a[2], a[3], b[2]});
            for (int w : {a[1], a[2], a[3], b[2]}) touched.insert(w);
            n.creases.erase({std::min(int(v), a[1]), std::max(int(v), a[1])});
            n.creases.erase({std::min(int(v), a[3]), std::max(int(v), a[3])});
            ++now;
        }
        if (!now) break;
        std::vector<std::vector<int>> faces;
        for (size_t f = 0; f < n.faces.size(); ++f)
            if (!dead[f]) faces.push_back(std::move(n.faces[f]));
        for (auto& F : add) faces.push_back(std::move(F));
        n.faces.swap(faces);
        done += now;
    }
    n.links();
    return done;
}

// The clean-up of the net (see SdfSubD.h, steps 1-3). `h`: the quads' size.
void cleanNet(Net& n, const SharpLines& L, const TriangleTree& surf, double h, int& placed, int* twos = nullptr, bool joint = false)
{
    n.links();
    // 1. Creases only where a true edge is.
    for (auto it = n.creases.begin(); it != n.creases.end();) {
        double da = 1e300, db = 1e300, dm = 1e300;
        L.nearest(n.pts[size_t(it->first)], -1, nullptr, &da);
        L.nearest(n.pts[size_t(it->second)], -1, nullptr, &db);
        L.nearest(0.5 * (n.pts[size_t(it->first)] + n.pts[size_t(it->second)]), -1, nullptr, &dm);
        if (std::max({da, db, dm}) > 0.5 * h) it = n.creases.erase(it);
        else ++it;
    }
    // Each true corner gets the nearest point of the net (a corner or creased one first), on it and tagged.
    std::set<int> kept;
    std::vector<int> netOf(L.corners.size(), -1);
    placed = 0;
    for (size_t c = 0; c < L.corners.size(); ++c) {
        const ON_3dPoint J = L.corners[c];
        int best = -1;
        double bd = 1e300;
        for (size_t v = 0; v < n.pts.size(); ++v) {
            if (kept.count(int(v)) || n.nb[v].empty()) continue;
            if (twos && n.nb[v].size() < 3) continue;  // card SDF-BAND: a fold's point (two edges) is no corner
            double d = n.pts[v].DistanceTo(J);
            if (n.corners.count(int(v))) d *= 0.5;
            else if (n.creaseCount(int(v)) > 0) d *= 0.75;
            if (d < bd) bd = d, best = int(v);
        }
        if (best < 0 || bd > 1.2 * h) continue;
        n.pts[size_t(best)] = J;
        kept.insert(best);
        netOf[c] = best;
        ++placed;
        // Its creases along each true line leaving the corner: the edge of the net that runs that way best.
        for (const ON_3dVector& d : L.cornerDirs[c]) {
            int bw = -1;
            double bc = std::cos(40 * ON_PI / 180);
            for (int w : n.nb[size_t(best)]) {
                ON_3dVector e = n.pts[size_t(w)] - J;
                if (!e.Unitize()) continue;
                if (const double cs = e * d; cs > bc) bc = cs, bw = w;
            }
            if (bw >= 0) n.creases.insert({std::min(best, bw), std::max(best, bw)});
        }
    }
    // 1b. Each true line traced through the net from corner to corner: the run of net edges that follows it best. Its
    // edges are the creases (the ones QuadRemesh found stay only along a line that could not be traced).
    std::vector<int> lineOf(n.pts.size(), -1);
    {
        std::set<std::pair<int, int>> traced;
        std::vector<char> ok(L.poly.size(), 0);
        for (size_t l = 0; l < L.poly.size(); ++l) {
            const auto& poly = L.poly[l];
            if (poly.size() < 2) continue;
            std::vector<double> acc(poly.size(), 0);
            for (size_t i = 1; i < poly.size(); ++i) acc[i] = acc[i - 1] + poly[i - 1].DistanceTo(poly[i]);
            const double len = acc.back();
            if (len < 0.5 * h) continue;
            const bool loop = L.ends[l][0] < 0 && L.ends[l][1] < 0 && poly.front().DistanceTo(poly.back()) < 1e-9 * (1 + len);
            // Distance to the part of the line between arc lengths s0 and s1.
            auto distTo = [&](const ON_3dPoint& p, double s0, double s1) {
                double bd = 1e300;
                for (size_t i = 1; i < poly.size(); ++i) {
                    if (acc[i] < s0 - 1e-9 || acc[i - 1] > s1 + 1e-9) continue;
                    bd = std::min(bd, p.DistanceTo(onSegment(p, poly[i - 1], poly[i])));
                }
                return bd;
            };
            auto pointAt = [&](double sv) {
                for (size_t i = 1; i < poly.size(); ++i)
                    if (acc[i] >= sv) {
                        const double t = acc[i] > acc[i - 1] ? (sv - acc[i - 1]) / (acc[i] - acc[i - 1]) : 0;
                        return poly[i - 1] + t * (poly[i] - poly[i - 1]);
                    }
                return poly.back();
            };
            auto nearestNet = [&](const ON_3dPoint& p) {
                int b = -1;
                double bd = 1e300;
                for (size_t v = 0; v < n.pts.size(); ++v)
                    if (!n.nb[v].empty())
                        if (const double d = n.pts[v].DistanceTo(p); d < bd) bd = d, b = int(v);
                return bd < 0.75 * h ? b : -1;
            };
            // The cheapest run of net edges from `from` to `to` near the line's part [s0, s1]: each edge costs its length,
            // more the farther it strays (edges more than a quad off are not taken).
            auto trace = [&](int from, int to, double s0, double s1, const std::set<int>& banned, std::vector<int>& out) {
                std::vector<double> cost(n.pts.size(), 1e300);
                std::vector<int> prev(n.pts.size(), -1);
                std::vector<double> off(n.pts.size(), -1);
                auto offOf = [&](int v) {
                    if (off[size_t(v)] < 0) off[size_t(v)] = distTo(n.pts[size_t(v)], s0, s1);
                    return off[size_t(v)];
                };
                using QE = std::pair<double, int>;
                std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
                cost[size_t(from)] = 0;
                q.push({0, from});
                while (!q.empty()) {
                    const auto [c, v] = q.top();
                    q.pop();
                    if (c > cost[size_t(v)]) continue;
                    if (v == to) break;
                    for (int w : n.nb[size_t(v)]) {
                        if (banned.count(w) && w != to) continue;
                        const double dw = w == to ? 0 : offOf(w);
                        if (dw > h) continue;
                        const double dm = distTo(0.5 * (n.pts[size_t(v)] + n.pts[size_t(w)]), s0, s1);
                        const double d = std::max(dw, dm) / (0.25 * h);
                        const double nc = c + n.pts[size_t(v)].DistanceTo(n.pts[size_t(w)]) * (1 + d * d);
                        if (nc < cost[size_t(w)]) cost[size_t(w)] = nc, prev[size_t(w)] = v, q.push({nc, w});
                    }
                }
                if (cost[size_t(to)] >= 1e299) return false;
                out.clear();
                for (int v = to; v >= 0; v = prev[size_t(v)]) out.push_back(v);
                std::reverse(out.begin(), out.end());
                return out.front() == from;
            };
            const int start = L.ends[l][0] >= 0 ? netOf[size_t(L.ends[l][0])] : nearestNet(poly.front());
            int end = L.ends[l][1] >= 0 ? netOf[size_t(L.ends[l][1])] : nearestNet(poly.back());
            std::vector<int> path;
            bool done = false;
            if (start >= 0 && loop) {
                // A loop: to the point halfway round along the first half, and back along the second.
                const int mid = nearestNet(pointAt(0.5 * len));
                std::vector<int> a, b;
                if (mid >= 0 && mid != start && trace(start, mid, 0, 0.5 * len, {}, a)) {
                    std::set<int> banned(a.begin(), a.end());
                    if (trace(mid, start, 0.5 * len, len, banned, b)) {
                        path = a;
                        path.insert(path.end(), b.begin() + 1, b.end());
                        done = true;
                    }
                }
            } else if (start >= 0 && end >= 0 && start != end) {
                done = trace(start, end, 0, len, {}, path);
            }
            if (std::getenv("DN_SDFCONV_DEBUG"))
                std::fprintf(stderr, "line %zu (%.1f %.1f %.1f)-(%.1f %.1f %.1f) len %.1f ends %d %d: %s, %zu edges\n", l, poly.front().x,
                             poly.front().y, poly.front().z, poly.back().x, poly.back().y, poly.back().z, len, L.ends[l][0], L.ends[l][1],
                             done ? "traced" : "NOT traced", path.empty() ? 0 : path.size() - 1);
            if (!done) continue;
            ok[l] = 1;
            for (size_t i = 1; i < path.size(); ++i)
                traced.insert({std::min(path[i - 1], path[i]), std::max(path[i - 1], path[i])});
            for (int v : path)
                if (!kept.count(v) && lineOf[size_t(v)] < 0) lineOf[size_t(v)] = int(l);
        }
        for (const auto& e : n.creases) {
            int la = -1;
            L.nearest(0.5 * (n.pts[size_t(e.first)] + n.pts[size_t(e.second)]), -1, &la);
            if (la < 0 || !ok[size_t(la)]) traced.insert(e);
        }
        n.creases.swap(traced);
    }
    // Corner tags: the true corners, and points where three or more creases meet.
    std::set<int> corners = kept;
    for (size_t v = 0; v < n.pts.size(); ++v)
        if (n.creaseCount(int(v)) >= 3) corners.insert(int(v));
    n.corners = corners;
    // 2. Along each crease: points evenly between their neighbours, on the true edge (the line they lie nearest).
    for (size_t v = 0; v < n.pts.size(); ++v) {
        if (n.corners.count(int(v)) || n.creaseCount(int(v)) == 0) continue;
        n.pts[v] = lineOf[v] >= 0 ? L.nearest(n.pts[v], lineOf[v]) : L.nearest(n.pts[v], -1, &lineOf[v]);
    }
    for (int it = 0; it < 40; ++it) {
        std::vector<ON_3dPoint> next(n.pts);
        for (size_t v = 0; v < n.pts.size(); ++v) {
            if (lineOf[v] < 0) continue;
            std::vector<int> cn;
            for (int w : n.nb[v])
                if (n.crease(int(v), w)) cn.push_back(w);
            if (cn.size() != 2) continue;
            const ON_3dPoint mid = 0.5 * (n.pts[size_t(cn[0])] + n.pts[size_t(cn[1])]);
            next[v] = L.nearest(n.pts[v] + 0.6 * (mid - n.pts[v]), lineOf[v]);
        }
        n.pts.swap(next);
    }
    if (twos) *twos = dissolveTwos(n);  // card SDF-BAND
    // 3. The other points evened out over the surface.
    std::vector<char> fixed(n.pts.size(), 0);
    for (size_t v = 0; v < n.pts.size(); ++v) fixed[v] = n.corners.count(int(v)) || n.creaseCount(int(v)) > 0;
    for (int it = 0; it < 12; ++it) {
        std::vector<ON_3dPoint> next(n.pts);
        for (size_t v = 0; v < n.pts.size(); ++v) {
            if (fixed[v] || n.vf[v].empty()) continue;
            ON_3dVector c(0, 0, 0);
            for (int f : n.vf[v]) {
                ON_3dVector fc(0, 0, 0);
                for (int w : n.faces[size_t(f)]) fc += ON_3dVector(n.pts[size_t(w)]);
                c += fc / double(n.faces[size_t(f)].size());
            }
            c /= double(n.vf[v].size());
            const ON_3dPoint want = n.pts[v] + 0.5 * (ON_3dPoint(c) - n.pts[v]);
            const auto nr = surf.nearest(want, 2 * h);
            next[v] = nr.triangle >= 0 ? nr.point : n.pts[v];
        }
        // Card SDF-BAND: the points along a crease slide on their line to where the grid's lines across meet it (half way
        // between their crease neighbours' middle and their other neighbours), not just evenly spaced: evenly spaced, a
        // point by a corner ran away from its row and left a wedge of a quad there.
        if (joint)
            for (size_t v = 0; v < n.pts.size(); ++v) {
                if (lineOf[v] < 0 || n.corners.count(int(v))) continue;
                std::vector<int> cn, on;
                for (int w : n.nb[v]) (n.crease(int(v), w) ? cn : on).push_back(w);
                if (cn.size() != 2 || on.empty()) continue;
                ON_3dVector o(0, 0, 0);
                for (int w : on) o += ON_3dVector(n.pts[size_t(w)]);
                o /= double(on.size());
                const ON_3dPoint mid = 0.5 * (n.pts[size_t(cn[0])] + n.pts[size_t(cn[1])]);
                const ON_3dPoint want = 0.5 * mid + 0.5 * ON_3dPoint(o);
                const ON_3dPoint to = L.nearest(n.pts[v] + 0.5 * (want - n.pts[v]), lineOf[v]);
                // not onto a crease neighbour (by a loose end the line stops: two points slid onto its end made an edge
                // of length 0 that openNURBS does not take)
                if (to.DistanceTo(n.pts[size_t(cn[0])]) > 0.05 * h && to.DistanceTo(n.pts[size_t(cn[1])]) > 0.05 * h) next[v] = to;
            }
        n.pts.swap(next);
    }
}

// ---------------------------------------------------------------- card SDF-BAND: the blend bands as even strips

// A closed polyline: its points, arc lengths, and the arc length of the point on it nearest p.
struct Loop {
    std::vector<ON_3dPoint> p;  // closed: the first point not repeated
    std::vector<double> acc;    // acc[i]: arc length at p[i]; acc[size] the whole length
    explicit Loop(std::vector<ON_3dPoint> pts) : p(std::move(pts))
    {
        acc.assign(p.size() + 1, 0);
        for (size_t i = 0; i < p.size(); ++i) acc[i + 1] = acc[i] + p[i].DistanceTo(p[(i + 1) % p.size()]);
    }
    double length() const { return acc.back(); }
    double param(const ON_3dPoint& q) const
    {
        double bd = 1e300, bs = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            const ON_3dPoint a = p[i], b = p[(i + 1) % p.size()];
            const ON_3dPoint x = onSegment(q, a, b);
            if (const double d = q.DistanceTo(x); d < bd) bd = d, bs = acc[i] + a.DistanceTo(x);
        }
        return bs;
    }
    ON_3dPoint at(double s) const
    {
        const double L = length();
        if (L <= 0) return p.front();
        s = std::fmod(s, L);
        if (s < 0) s += L;
        const size_t i = size_t(std::upper_bound(acc.begin(), acc.end(), s) - acc.begin()) - 1;
        const size_t k = std::min(i, p.size() - 1);
        const double l = acc[k + 1] - acc[k];
        const double t = l > 0 ? (s - acc[k]) / l : 0;
        return p[k] + t * (p[(k + 1) % p.size()] - p[k]);
    }
};

// The cheapest run of net edges from `from` to `to` near the polyline part [s0, s1] of `poly` (arc lengths `acc`); each
// edge costs its length, more the farther it strays; points in `banned` are not passed.
bool traceNear(const Net& n, const std::vector<ON_3dPoint>& poly, const std::vector<double>& acc, int from, int to, double s0, double s1,
               const std::set<int>& banned, double h, std::vector<int>& out)
{
    auto distTo = [&](const ON_3dPoint& p) {
        double bd = 1e300;
        for (size_t i = 1; i < poly.size(); ++i) {
            if (acc[i] < s0 - 1e-9 || acc[i - 1] > s1 + 1e-9) continue;
            bd = std::min(bd, p.DistanceTo(onSegment(p, poly[i - 1], poly[i])));
        }
        return bd;
    };
    std::unordered_map<int, double> cost{{from, 0}}, off;
    std::unordered_map<int, int> prev;
    auto offOf = [&](int v) {
        auto it = off.find(v);
        if (it != off.end()) return it->second;
        return off[v] = distTo(n.pts[size_t(v)]);
    };
    using QE = std::pair<double, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> q;
    q.push({0, from});
    bool found = false;
    while (!q.empty()) {
        const auto [c, v] = q.top();
        q.pop();
        if (c > cost[v]) continue;
        if (v == to) {
            found = true;
            break;
        }
        for (int w : n.nb[size_t(v)]) {
            if (banned.count(w) && w != to) continue;
            const double dw = w == to ? 0 : offOf(w);
            if (dw > h) continue;
            const double dm = distTo(0.5 * (n.pts[size_t(v)] + n.pts[size_t(w)]));
            const double d = std::max(dw, dm) / (0.25 * h);
            const double nc = c + n.pts[size_t(v)].DistanceTo(n.pts[size_t(w)]) * (1 + d * d);
            auto it = cost.find(w);
            if (it == cost.end() || nc < it->second) cost[w] = nc, prev[w] = v, q.push({nc, w});
        }
    }
    if (!found) return false;
    out.clear();
    for (int v = to; v != from; v = prev[v]) out.push_back(v);
    out.push_back(from);
    std::reverse(out.begin(), out.end());
    return true;
}

// A closed border line traced through the net as a loop of points (the first not repeated); empty when it cannot be.
std::vector<int> traceLoop(const Net& n, const std::vector<ON_3dPoint>& line, double h)
{
    std::vector<ON_3dPoint> poly = line;
    if (poly.size() < 4 || poly.front().DistanceTo(poly.back()) > 1e-6 * (1 + h)) return {};
    std::vector<double> acc(poly.size(), 0);
    for (size_t i = 1; i < poly.size(); ++i) acc[i] = acc[i - 1] + poly[i - 1].DistanceTo(poly[i]);
    const double len = acc.back();
    if (len < 4 * h) return {};
    auto nearestNet = [&](const ON_3dPoint& p) {
        int b = -1;
        double bd = 1e300;
        for (size_t v = 0; v < n.pts.size(); ++v)
            if (!n.nb[v].empty())
                if (const double d = n.pts[v].DistanceTo(p); d < bd) bd = d, b = int(v);
        return bd < 0.75 * h ? b : -1;
    };
    const Loop lp(std::vector<ON_3dPoint>(poly.begin(), poly.end() - 1));
    // Three stations a third of the way round each other, traced in turn (each part banning the ones before).
    int st[3];
    for (int k = 0; k < 3; ++k)
        if ((st[k] = nearestNet(lp.at(len * k / 3.0))) < 0) return {};
    if (st[0] == st[1] || st[1] == st[2] || st[0] == st[2]) return {};
    std::vector<int> loop;
    std::set<int> banned;
    for (int k = 0; k < 3; ++k) {
        std::vector<int> part;
        const double s0 = len * k / 3.0, s1 = len * (k + 1) / 3.0;
        // The last part runs back to the start, past the end of the polyline: its arc lengths wrap.
        std::set<int> ban = banned;
        if (k < 2) ban.insert(st[0]);
        if (!traceNear(n, poly, acc, st[k], st[(k + 1) % 3], s0 - 0.5 * h, std::min(s1 + 0.5 * h, len), ban, h, part)) {
            if (k != 2 || !traceNear(n, poly, acc, st[k], st[0], s0 - 0.5 * h, len, ban, h, part)) return {};
        }
        for (size_t i = 0; i + 1 < part.size(); ++i) loop.push_back(part[i]), banned.insert(part[i]);
    }
    std::set<int> uniq(loop.begin(), loop.end());
    if (uniq.size() != loop.size() || loop.size() < 4) return {};
    return loop;
}

// The band between two border loops of the net rebuilt as a strip: rows of quads along it (2-4, steady), rungs across it
// where each border point meets the other border, the two borders' different counts taken up in the middle of the strip
// (one corner of three and one of five per two points). Gives false (the net as it was) when the band is not a clean ring
// between the two loops.
bool stripBand(Net& n, std::vector<int> A, std::vector<int> Bl, const TriangleTree& surf, const Bands& B, int band, double h,
               int& rowsOut)
{
    n.links();
    auto key = [](int a, int b) { return std::make_pair(std::min(a, b), std::max(a, b)); };
    std::set<std::pair<int, int>> chainEdges;
    for (const auto* C : {&A, &Bl})
        for (size_t i = 0; i < C->size(); ++i) chainEdges.insert(key((*C)[i], (*C)[(i + 1) % C->size()]));
    {
        std::set<int> a(A.begin(), A.end());
        for (int v : Bl)
            if (a.count(v)) {
                if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "  strip: the borders touch\n");
                return false;
            }
    }
    // The faces of the band: those whose middle lies in it, and every face reached from them without crossing a border.
    std::map<std::pair<int, int>, std::vector<int>> ef;
    for (size_t f = 0; f < n.faces.size(); ++f) {
        const auto& F = n.faces[f];
        for (size_t k = 0; k < F.size(); ++k) ef[key(F[k], F[(k + 1) % F.size()])].push_back(int(f));
    }
    // The faces split into pieces by the two loops; the band is the piece holding most faces whose middle lies in it.
    std::vector<int> comp(n.faces.size(), -1);
    std::vector<size_t> compSize, compSeeds;
    for (size_t f0 = 0; f0 < n.faces.size(); ++f0) {
        if (comp[f0] >= 0) continue;
        const int c = int(compSize.size());
        compSize.push_back(0), compSeeds.push_back(0);
        std::vector<int> stack{int(f0)};
        comp[f0] = c;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            ++compSize[size_t(c)];
            const auto& F = n.faces[size_t(f)];
            for (size_t k = 0; k < F.size(); ++k) {
                const auto e = key(F[k], F[(k + 1) % F.size()]);
                if (chainEdges.count(e)) continue;
                for (int g : ef[e])
                    if (comp[size_t(g)] < 0) comp[size_t(g)] = c, stack.push_back(g);
            }
        }
    }
    size_t seeds = 0;
    for (size_t f = 0; f < n.faces.size(); ++f) {
        ON_3dPoint c(0, 0, 0);
        for (int v : n.faces[f]) c += n.pts[size_t(v)];
        c = c / double(n.faces[f].size());
        const auto nr = surf.nearest(c, 2 * h);
        if (nr.triangle >= 0 && B.bandOf[size_t(nr.triangle)] == band) ++compSeeds[size_t(comp[f])], ++seeds;
    }
    int bestComp = -1;
    for (size_t c = 0; c < compSize.size(); ++c)
        if (compSeeds[c] > 0 && (bestComp < 0 || compSeeds[c] > compSeeds[size_t(bestComp)])) bestComp = int(c);
    std::vector<char> in(n.faces.size(), 0);
    size_t count = 0;
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (bestComp >= 0 && comp[f] == bestComp) in[f] = 1, ++count;
    if (bestComp < 0 || compSize.size() < 2 || count > 4 * seeds + 40) {
        if (std::getenv("DN_SDFCONV_DEBUG"))
            std::fprintf(stderr, "  strip: %zu pieces, %zu seed faces, the band's piece %zu faces\n", compSize.size(), seeds, count);
        return false;
    }
    // Its outline must be exactly the two loops.
    std::set<std::pair<int, int>> outline;
    for (const auto& [e, fs] : ef) {
        int k = 0;
        for (int f : fs) k += in[size_t(f)];
        if (k == 1) outline.insert(e);
    }
    if (outline != chainEdges) {
        if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "  strip: outline %zu edges, loops %zu\n", outline.size(), chainEdges.size());
        return false;
    }
    std::set<int> inner;
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (in[f])
            for (int v : n.faces[f]) inner.insert(v);
    for (int v : A) inner.erase(v);
    for (int v : Bl) inner.erase(v);
    for (int v : inner)
        if (n.corners.count(v)) {
            if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "  strip: a corner inside\n");
            return false;
        }
    // The loops turned the way the band's faces run along them.
    auto runsAlong = [&](const std::vector<int>& C) {
        const int a = C[0], b = C[1];
        for (int f : ef[key(a, b)]) {
            if (!in[size_t(f)]) continue;
            const auto& F = n.faces[size_t(f)];
            for (size_t k = 0; k < F.size(); ++k)
                if (F[k] == a && F[(k + 1) % F.size()] == b) return true;
        }
        return false;
    };
    if (!runsAlong(A)) std::reverse(A.begin(), A.end());
    if (!runsAlong(Bl)) std::reverse(Bl.begin(), Bl.end());
    std::vector<int> V(Bl.rbegin(), Bl.rend());  // the other border, the same way round as A
    const size_t p = A.size(), q = V.size();
    std::vector<ON_3dPoint> pa, pv;
    for (int v : A) pa.push_back(n.pts[size_t(v)]);
    for (int v : V) pv.push_back(n.pts[size_t(v)]);
    const Loop lv(pv);
    const double LV = lv.length();
    // Each point of A at its place along V (made to go one way round), and each point of V back on A.
    // Each point of A at its place along V: A's own arc length scaled to V's, shifted by where its points lie nearest V
    // (that shift smoothed round the loop, so neighbouring rungs never cross or meet).
    std::vector<double> u(p);
    {
        std::vector<double> accA(p + 1, 0);
        for (size_t i = 0; i < p; ++i) accA[i + 1] = accA[i] + pa[i].DistanceTo(pa[(i + 1) % p]);
        const double LA = accA[p];
        if (LA <= 0 || LV <= 0) return false;
        std::vector<double> d(p);
        double prev = 0;
        for (size_t i = 0; i < p; ++i) {
            const double prop = accA[i] / LA * LV;
            double x = std::remainder(lv.param(pa[i]) - prop, LV);
            if (i > 0) x = prev + std::remainder(x - prev, LV);  // unwrapped
            d[i] = prev = x;
        }
        // The two borders must run the same way round: the shift then changes little in all.
        if (std::abs(std::remainder(d[p - 1] - d[0], LV)) > 0.25 * LV && std::abs(d[p - 1] - d[0]) > 0.5 * LV) {
            if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "  strip: the borders run opposite ways\n");
            return false;
        }
        const int w = std::max(1, int(p / 8));
        std::vector<double> sm(p);
        for (size_t i = 0; i < p; ++i) {
            double sum = 0;
            for (int k = -w; k <= w; ++k) {
                const long j = (long(i) + k + long(p)) % long(p);
                // the unwrapped shift across the start
                double x = d[size_t(j)];
                sum += x;
            }
            sm[i] = sum / (2 * w + 1);
        }
        double minStep = 1e300;
        for (size_t i = 0; i < p; ++i) {
            u[i] = accA[i] / LA * LV + sm[i];
            if (i > 0) {
                const double step = (accA[i] - accA[i - 1]) / LA * LV;
                minStep = std::min(minStep, step);
                u[i] = std::max(u[i], u[i - 1] + 0.3 * step);
            }
        }
        if (u[p - 1] - u[0] >= LV - 0.1 * minStep) return false;
    }
    // The width (mean rung) and the rows.
    double width = 0;
    for (size_t i = 0; i < p; ++i) width += pa[i].DistanceTo(lv.at(u[i]));
    width /= double(p);
    int rows = std::clamp(int(std::lround(width / (0.8 * h))), 2, 4);
    rowsOut = rows;
    // The point of A at V's place s (the inverse of u, between A's points).
    auto onA = [&](double s) {
        // s in [u0, u0 + LV)
        double x = s;
        while (x < u[0]) x += LV;
        while (x >= u[0] + LV) x -= LV;
        for (size_t i = 0; i < p; ++i) {
            const double s0 = u[i], s1 = i + 1 < p ? u[i + 1] : u[0] + LV;
            if (x >= s0 && x <= s1) {
                const double t = s1 > s0 ? (x - s0) / (s1 - s0) : 0;
                return pa[i] + t * (pa[(i + 1) % p] - pa[i]);
            }
        }
        return pa[0];
    };
    std::vector<double> vs(q);
    for (size_t j = 0; j < q; ++j) vs[j] = lv.acc[j];
    auto onSurf = [&](const ON_3dPoint& x) {
        const auto nr = surf.nearest(x, 2 * h);
        return nr.triangle >= 0 ? nr.point : x;
    };
    // A rung walked over the surface from x to y (small steps, each put back on the surface), its points at fractions t.
    auto rung = [&](const ON_3dPoint& x, const ON_3dPoint& y, int rows) {
        std::vector<ON_3dPoint> path{x};
        ON_3dPoint c = x;
        const double step = 0.15 * h;
        for (int it = 0; it < 4000; ++it) {
            ON_3dVector d = y - c;
            const double l = d.Length();
            if (l <= step) break;
            d.Unitize();
            c = onSurf(c + step * d);
            path.push_back(c);
        }
        path.push_back(y);
        std::vector<double> acc(path.size(), 0);
        for (size_t i = 1; i < path.size(); ++i) acc[i] = acc[i - 1] + path[i - 1].DistanceTo(path[i]);
        std::vector<ON_3dPoint> out;
        for (int r = 1; r < rows; ++r) {
            const double sv = acc.back() * r / rows;
            size_t i = 1;
            while (i + 1 < path.size() && acc[i] < sv) ++i;
            const double t = acc[i] > acc[i - 1] ? (sv - acc[i - 1]) / (acc[i] - acc[i - 1]) : 0;
            out.push_back(onSurf(path[i - 1] + std::clamp(t, 0.0, 1.0) * (path[i] - path[i - 1])));
        }
        return out;
    };
    // The rows: 0 = A, rows = V; rows up to `k` have A's points, the rest V's.
    const size_t firstNew = n.pts.size();
    const int k = (rows - 1) / 2;
    std::vector<std::vector<int>> R(size_t(rows + 1));
    R[0] = A;
    R[size_t(rows)] = V;
    for (int r = 1; r < rows; ++r) R[size_t(r)].reserve(r <= k ? p : q);
    for (size_t i = 0; i < p; ++i) {
        const auto pts = rung(pa[i], lv.at(u[i]), rows);
        for (int r = 1; r <= k; ++r) {
            n.pts.push_back(pts[size_t(r - 1)]);
            R[size_t(r)].push_back(int(n.pts.size()) - 1);
        }
    }
    for (size_t j = 0; j < q; ++j) {
        const auto pts = rung(onA(vs[j]), pv[j], rows);
        for (int r = k + 1; r < rows; ++r) {
            n.pts.push_back(pts[size_t(r - 1)]);
            R[size_t(r)].push_back(int(n.pts.size()) - 1);
        }
    }
    // The faces: rows of the same kind joined rung to rung; between A's kind and V's, by their places along V.
    std::vector<std::vector<int>> made;
    for (int r = 0; r < rows; ++r) {
        const auto& U = R[size_t(r)];
        const auto& W = R[size_t(r + 1)];
        const bool cross = (r <= k) != (r + 1 <= k);
        if (!cross) {
            for (size_t i = 0; i < U.size(); ++i)
                made.push_back({U[i], U[(i + 1) % U.size()], W[(i + 1) % W.size()], W[i]});
            continue;
        }
        // Merge by place: U at u[i], W at vs[j] (W's start: the first at or after u[0]).
        const size_t P = U.size(), Q = W.size();
        size_t j0 = 0;
        {
            double best = 1e300;
            for (size_t j = 0; j < Q; ++j) {
                double d = vs[j] - u[0];
                d -= LV * std::floor(d / LV);
                if (d < best) best = d, j0 = j;
            }
        }
        auto wpos = [&](size_t jj) {  // jj = 0..Q, unwrapped from u[0]
            double d = vs[(j0 + jj) % Q] - u[0];
            d -= LV * std::floor(d / LV);
            return u[0] + d + (jj >= Q ? LV : 0);
        };
        auto upos = [&](size_t ii) { return ii < P ? u[ii] : u[0] + LV; };
        // Moves: 'U' advances along U, 'W' along W, by which comes next.
        std::string moves;
        size_t i = 0, j = 0;
        while (i < P || j < Q) {
            if (j >= Q || (i < P && upos(i + 1) <= wpos(j + 1))) moves += 'U', ++i;
            else moves += 'W', ++j;
        }
        // Paired into faces; a lone move left over makes a three-sided face.
        i = 0, j = 0;
        auto Ui = [&](size_t x) { return U[x % P]; };
        auto Wj = [&](size_t x) { return W[(j0 + x) % Q]; };
        for (size_t m = 0; m < moves.size(); m += 2) {
            const char a = moves[m], b = m + 1 < moves.size() ? moves[m + 1] : 0;
            if ((a == 'U' && b == 'W') || (a == 'W' && b == 'U')) {
                made.push_back({Ui(i), Ui(i + 1), Wj(j + 1), Wj(j)});
                ++i, ++j;
            } else if (a == 'U' && b == 'U') {
                made.push_back({Ui(i), Ui(i + 1), Ui(i + 2), Wj(j)});
                i += 2;
            } else if (a == 'W' && b == 'W') {
                made.push_back({Ui(i), Wj(j + 2), Wj(j + 1), Wj(j)});
                j += 2;
            } else if (a == 'U') {
                made.push_back({Ui(i), Ui(i + 1), Wj(j)});
                ++i;
            } else {
                made.push_back({Ui(i), Wj(j + 1), Wj(j)});
                ++j;
            }
        }
    }
    std::set<int> onChain(A.begin(), A.end());
    onChain.insert(V.begin(), V.end());
    // The old faces out, the strip in; creases inside the band dropped.
    std::vector<std::vector<int>> faces;
    for (size_t f = 0; f < n.faces.size(); ++f)
        if (!in[f]) faces.push_back(std::move(n.faces[f]));
    for (auto& F : made) faces.push_back(std::move(F));
    n.faces.swap(faces);
    for (auto it = n.creases.begin(); it != n.creases.end();) {
        if (inner.count(it->first) || inner.count(it->second) || (onChain.count(it->first) && onChain.count(it->second) && !chainEdges.count(*it)))
            it = n.creases.erase(it);
        else
            ++it;
    }
    n.links();
    // The strip's own points evened out (each towards the middle of its faces, put back on the surface): the corners of
    // three and five open up, no face left thin.
    for (int it = 0; it < 15; ++it) {
        std::vector<ON_3dPoint> next(n.pts.begin() + long(firstNew), n.pts.end());
        for (size_t v = firstNew; v < n.pts.size(); ++v) {
            if (n.vf[v].empty()) continue;
            ON_3dVector c(0, 0, 0);
            for (int f : n.vf[v]) {
                ON_3dVector fc(0, 0, 0);
                for (int w : n.faces[size_t(f)]) fc += ON_3dVector(n.pts[size_t(w)]);
                c += fc / double(n.faces[size_t(f)].size());
            }
            c /= double(n.vf[v].size());
            next[v - firstNew] = onSurf(n.pts[v] + 0.6 * (ON_3dPoint(c) - n.pts[v]));
        }
        std::copy(next.begin(), next.end(), n.pts.begin() + long(firstNew));
    }
    return true;
}

// Every band with two closed border loops (one on each part) rebuilt as a strip. Gives how many.
int stripBands(Net& n, const Bands& B, const TriangleTree& surf, double h, std::vector<int>& rows)
{
    int done = 0;
    for (int b = 0; b < B.count; ++b) {
        std::vector<size_t> lines;
        for (size_t l = 0; l < B.borders.size(); ++l)
            if (B.borderBand[l] == b) lines.push_back(l);
        if (lines.size() != 2 || B.borderPart[lines[0]] == B.borderPart[lines[1]]) continue;
        n.links();
        const std::vector<int> A = traceLoop(n, B.borders[lines[0]], h);
        const std::vector<int> C = traceLoop(n, B.borders[lines[1]], h);
        if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "band %d: loops of %zu and %zu points\n", b, A.size(), C.size());
        if (A.empty() || C.empty()) continue;
        int r = 0;
        const Net keep = n;
        if (stripBand(n, A, C, surf, B, b, h, r)) {
            ++done;
            rows.push_back(r);
        } else {
            n = keep;
            if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "band %d: not a clean ring, left\n", b);
        }
    }
    return done;
}

// Card SDF-BAND: the numbers of the bands and of the sharp lines' loose ends (see SdfSubDResult).
void bandNumbers(SdfSubDResult& r, const Net& m, const Bands& B, const TriangleTree& surf, const SharpLines& L, const ON_SubD& subd,
                 double h)
{
    const size_t nv = m.pts.size();
    // Per point: in a band (its nearest triangle is), and on which border line.
    std::vector<int> bandOf(nv, -1), border(nv, -1);
    for (size_t v = 0; v < nv; ++v) {
        if (m.nb[v].empty()) continue;
        const auto nr = surf.nearest(m.pts[v]);
        if (nr.triangle >= 0) bandOf[v] = B.bandOf[size_t(nr.triangle)];
        double bd = 0.15 * h;
        for (size_t l = 0; l < B.borders.size(); ++l) {
            const auto& line = B.borders[l];
            for (size_t i = 1; i < line.size(); ++i)
                if (const double d = m.pts[v].DistanceTo(onSegment(m.pts[v], line[i - 1], line[i])); d < bd) bd = d, border[v] = int(l);
        }
        if (border[v] >= 0) bandOf[v] = B.borderBand[size_t(border[v])];
    }
    // Faces in a band: all their points in it, one at least inside (not on a border).
    std::vector<double> lens;
    std::set<std::pair<int, int>> seen;
    for (const auto& F : m.faces) {
        int b = -2;
        bool inner = false;
        for (int v : F) {
            if (bandOf[size_t(v)] < 0 || (b != -2 && bandOf[size_t(v)] != b)) {
                b = -1;
                break;
            }
            b = bandOf[size_t(v)];
            inner = inner || border[size_t(v)] < 0;
        }
        if (b < 0 || !inner) continue;
        ++r.bandFaces;
        for (size_t k = 0; k < F.size(); ++k) {
            const int a = F[k], c = F[(k + 1) % F.size()];
            if (seen.insert({std::min(a, c), std::max(a, c)}).second) lens.push_back(m.pts[size_t(a)].DistanceTo(m.pts[size_t(c)]));
        }
    }
    if (!lens.empty()) {
        double mean = 0, var = 0;
        for (double l : lens) mean += l;
        mean /= double(lens.size());
        for (double l : lens) var += (l - mean) * (l - mean);
        r.bandSpread = mean > 0 ? std::sqrt(var / double(lens.size())) / mean : 0;
    }
    // Rows: from each point on a border, the fewest edges through the band to a border of the same band on the other part.
    bool any = false;
    for (size_t v = 0; v < nv; ++v) {
        if (border[v] < 0) continue;
        const int bd = B.borderBand[size_t(border[v])], part = B.borderPart[size_t(border[v])];
        std::vector<int> dist(nv, -1);
        std::vector<int> queue{int(v)};
        dist[v] = 0;
        int found = -1;
        for (size_t qi = 0; qi < queue.size() && found < 0; ++qi) {
            const int u = queue[qi];
            if (dist[size_t(u)] > 12) break;
            for (int w : m.nb[size_t(u)]) {
                if (dist[size_t(w)] >= 0 || bandOf[size_t(w)] != bd) continue;
                dist[size_t(w)] = dist[size_t(u)] + 1;
                if (border[size_t(w)] >= 0 && B.borderPart[size_t(border[size_t(w)])] != part) {
                    found = dist[size_t(w)];
                    break;
                }
                if (border[size_t(w)] < 0) queue.push_back(w);
            }
        }
        if (found < 0) continue;
        r.bandRowsMin = any ? std::min(r.bandRowsMin, found) : found;
        r.bandRowsMax = any ? std::max(r.bandRowsMax, found) : found;
        any = true;
    }
    // Loose ends: a sharp line's end at no corner (where it fades into a blend); the limit surface's largest distance
    // from the SDF within two quads of it.
    std::vector<ON_3dPoint> ends;
    for (size_t l = 0; l < L.poly.size(); ++l) {
        const auto& poly = L.poly[l];
        if (poly.size() < 2 || poly.front().DistanceTo(poly.back()) < 1e-9) continue;
        if (L.ends[l][0] < 0) ends.push_back(poly.front());
        if (L.ends[l][1] < 0) ends.push_back(poly.back());
    }
    r.looseEnds = int(ends.size());
    if (!ends.empty()) {
        const ON_Mesh sm = subdSurfaceMesh(subd, 2);
        for (int v = 0; v < sm.VertexCount(); ++v) {
            const ON_3dPoint p = sm.Vertex(v);
            bool near = false;
            for (const ON_3dPoint& e : ends) near = near || p.DistanceTo(e) < 2 * h;
            if (near) r.looseDeviation = std::max(r.looseDeviation, surf.nearest(p).distance);
        }
    }
}

}  // namespace

std::string SdfSubDResult::text() const
{
    char buf[800];
    std::snprintf(buf, sizeof buf,
                  "%d faces (%d quads), %d creased edges, %d corners (%d of the %d true corners got one), genus %d (the surface's %d), "
                  "extraordinary points %d (%d on or next to a crease, %d in sharp places), creases off their edges %.3g, deviation "
                  "from the surface max %.3g, mean %.3g (the whole limit surface max %.3g, mean %.3g), %d thin quads; %.2f s (%d layout(s) %.2f s, fit %.2f s)",
                  faces, quads, creases, corners, cornersPlaced, trueCorners, genus, surfaceGenus, extraordinary,
                  extraordinaryOnCreases, extraordinarySharp, creaseOff, deviation, meanDeviation, surfaceDeviation,
                  meanSurfaceDeviation, thinFaces, seconds, layouts,
                  remeshSeconds, fitSeconds);
    std::string out = buf;
    if (bands > 0) {
        std::snprintf(buf, sizeof buf, "; %d blend band(s): %d faces, edge lengths spread %.2f, %d-%d rows across", bands, bandFaces,
                      bandSpread, bandRowsMin, bandRowsMax);
        out += buf;
    }
    if (looseEnds > 0) {
        std::snprintf(buf, sizeof buf, "; %d sharp line end(s) fading into a blend, the surface within %.3g of the SDF there", looseEnds,
                      looseDeviation);
        out += buf;
    }
    return out;
}

namespace {

// How far a result is past what a good one has: 0, good (the numbers it is said with; tests/test_sdf_conv.cpp).
double faults(const SdfSubDResult& r, double size)
{
    if (!r.subd) return 1e300;
    const double faces = std::max(1, r.faces);
    auto over = [](double is, double may) { return std::max(0.0, is / may - 1); };
    double f = over(r.creaseOff, 1e-3 * size) + over(r.thinFaces, std::max(4.0, faces / 70)) +
               over(r.extraordinarySharp, std::max(10.0, faces / 95)) + over(r.deviation, 2e-3 * size);
    if (r.looseEnds == 0) f += over(r.surfaceDeviation, 1e-2 * size);  // a sharp line fading into a blend: always off there
    if (r.genus != r.surfaceGenus) f += 1000;
    f += 100 * std::abs(r.trueCorners - r.cornersPlaced);
    return f;
}

SdfSubDResult sdfSubDOnce(const ON_Mesh& mesh, const std::vector<int>& source, const SdfSubDSettings& s);

}  // namespace

// Card 77L: which layout QuadRemesh finds turns on hairs of the mesh (a few thin faces more or less: 12 extraordinary points
// or 237 on the same box with a ball blended on). A poor one is measured as such, so it is made again with slightly other
// quad counts, and the best kept.
SdfSubDResult sdfSubD(const ON_Mesh& mesh, const std::vector<int>& source, const SdfSubDSettings& s)
{
    const auto t0 = Clock::now();
    SdfSubDResult best = sdfSubDOnce(mesh, source, s);
    if (!best.subd || !s.bandClean || std::getenv("DN_SDFCONV_NO_CLEAN") || std::getenv("DN_SDFBAND_OLD")) return best;
    const double size = mesh.BoundingBox().Diagonal().Length();
    double least = faults(best, size);
    int layouts = best.layouts;
    for (const double more : {1.08, 0.92, 1.18}) {
        if (least <= 0 || interrupted()) break;
        SdfSubDSettings other = s;
        other.quads = std::max(20, int(std::lround(s.quads * more)));
        SdfSubDResult r = sdfSubDOnce(mesh, source, other);
        layouts += r.layouts;
        if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "another layout, %d quads: faults %.3g (best %.3g)\n", other.quads, faults(r, size), least);
        if (const double f = faults(r, size); f < least) least = f, best = std::move(r);
    }
    best.layouts = layouts;
    best.seconds = since(t0);
    return best;
}

namespace {

SdfSubDResult sdfSubDOnce(const ON_Mesh& mesh, const std::vector<int>& source, const SdfSubDSettings& s)
{
    const auto t0 = Clock::now();
    SdfSubDResult r;
    if (mesh.FaceCount() == 0) {
        r.why = "The surface has no faces.";
        return r;
    }
    const double size = mesh.BoundingBox().Diagonal().Length();
    SharpLines L = sharpLines(mesh, source, s.hardAngle);
    r.surfaceGenus = L.genus;
    r.trueCorners = int(L.corners.size());
    const Bands B = bandsOf(mesh, source);
    r.bands = B.count;
    if (std::getenv("DN_SDFCONV_DEBUG")) {
        std::fprintf(stderr, "bands %d area %.1f, border lines %zu\n", B.count, B.area, B.borders.size());
        for (size_t l = 0; l < B.borders.size(); ++l) {
            double len = 0;
            for (size_t i = 1; i < B.borders[l].size(); ++i) len += B.borders[l][i - 1].DistanceTo(B.borders[l][i]);
            const auto& a = B.borders[l].front();
            const auto& b = B.borders[l].back();
            std::fprintf(stderr, "  border %zu band %d part %d: %zu pts len %.1f (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n", l, B.borderBand[l],
                         B.borderPart[l], B.borders[l].size(), len, a.x, a.y, a.z, b.x, b.y, b.z);
        }
        for (size_t l = 0; l < L.poly.size(); ++l)
            if (L.ends[l][0] < 0 || L.ends[l][1] < 0)
                std::fprintf(stderr, "  sharp line %zu ends %d %d, %zu pts (%.1f %.1f %.1f)-(%.1f %.1f %.1f)\n", l, L.ends[l][0], L.ends[l][1],
                             L.poly[l].size(), L.poly[l].front().x, L.poly[l].front().y, L.poly[l].front().z, L.poly[l].back().x,
                             L.poly[l].back().y, L.poly[l].back().z);
    }
    const TriangleTree surf(B.tris);
    double area = 0;
    for (const auto& t : surf.triangles()) area += 0.5 * ON_CrossProduct(t[1] - t[0], t[2] - t[0]).Length();

    // The layout: tried again another way when its genus is not the surface's.
    const bool clean = !std::getenv("DN_SDFCONV_NO_CLEAN");  // for before / after pictures
    // Card SDF-BAND: specks of sharp line and their corners dropped, folds (points with two edges) taken out, crease points
    // slid to where the grid meets them (DN_SDFBAND_OLD=1: as SDF-CONV left them). The bands rebuilt as strips between
    // their border loops (with the borders as QuadRemesh guides) is a trial only (DN_SDFBAND_STRIP=1): it measured worse
    // (see docs/commands/sdf.md, "SDF-BAND 完成").
    const bool band = clean && s.bandClean && !std::getenv("DN_SDFBAND_OLD");
    const bool strips = band && std::getenv("DN_SDFBAND_STRIP");
    QuadRemeshResult best;
    const auto tr = Clock::now();
    for (int way = 0; way < 3; ++way) {
        QuadRemeshSettings qs;
        qs.targetQuads = way == 2 ? int(s.quads * 1.5) : s.quads;
        qs.detectHardEdges = true;
        qs.hardAngle = s.hardAngle;
        qs.globalLayout = way != 1;
        if (strips) qs.guides = B.borders;  // the bands' borders become runs of edges (the strips start from them)
        QuadRemeshResult q = quadRemesh(mesh, qs);
        ++r.layouts;
        if (!q.ok) {
            if (!best.ok) best.why = q.why;
            continue;
        }
        Net probe;
        probe.pts = q.pts, probe.faces = q.faces;
        const bool right = L.genus < 0 || probe.genus() == L.genus;
        if (!best.ok || right) best = std::move(q);
        if (right || !clean) break;
    }
    r.remeshSeconds = since(tr);
    if (!best.ok) {
        r.why = best.why.empty() ? "The quads could not be laid out." : best.why;
        return r;
    }
    Net n;
    n.pts = best.pts, n.faces = best.faces, n.creases = best.creases, n.corners = best.corners;
    const double h = std::sqrt(area / std::max(1, int(n.faces.size())));
    if (band) {
        // Card SDF-BAND: specks of sharp line next to a band (the patches' noise: short lines, and the corners only such
        // lines meet) are no lines and no corners.
        std::vector<double> len(L.poly.size(), 0);
        for (size_t l = 0; l < L.poly.size(); ++l)
            for (size_t i = 1; i < L.poly[l].size(); ++i) len[l] += L.poly[l][i - 1].DistanceTo(L.poly[l][i]);
        // A corner is where two long lines (or more) meet; one long line ending at specks only is a loose end (a corner
        // tag there pinched the surface: the limit surface was 2.4 off where a pyramid edge runs into the blend).
        std::vector<int> longEnds(L.corners.size(), 0);
        for (size_t l = 0; l < L.poly.size(); ++l)
            if (len[l] >= 1.5 * h)
                for (int e : L.ends[l])
                    if (e >= 0) ++longEnds[size_t(e)];
        std::vector<char> realCorner(L.corners.size(), 0);
        for (size_t c = 0; c < L.corners.size(); ++c) realCorner[c] = longEnds[c] >= 2;
        std::vector<char> drop(L.poly.size(), 0);
        for (size_t l = 0; l < L.poly.size(); ++l) {
            const bool loop = L.poly[l].size() > 2 && L.poly[l].front().DistanceTo(L.poly[l].back()) < 1e-9;
            bool noise = !loop && len[l] < 1.5 * h;
            for (int e : L.ends[l]) noise = noise && (e < 0 || !realCorner[size_t(e)]);
            drop[l] = noise;
        }
        std::vector<int> remap(L.corners.size(), -1);
        SharpLines K;
        K.genus = L.genus;
        for (size_t c = 0; c < L.corners.size(); ++c)
            if (realCorner[c]) remap[c] = int(K.corners.size()), K.corners.push_back(L.corners[c]), K.cornerDirs.push_back(L.cornerDirs[c]);
        for (size_t i = 0; i < L.seg.size(); ++i)
            if (!drop[size_t(L.line[i])]) K.seg.push_back(L.seg[i]), K.line.push_back(L.line[i]);
        K.poly = L.poly;
        K.ends = L.ends;
        for (size_t l = 0; l < L.poly.size(); ++l) {
            if (drop[l]) K.poly[l].clear();
            for (int& e : K.ends[l]) e = e >= 0 ? remap[size_t(e)] : -1;
        }
        if (std::getenv("DN_SDFCONV_DEBUG"))
            std::fprintf(stderr, "sharp lines: %zu corners kept of %zu\n", K.corners.size(), L.corners.size());
        L = std::move(K);
        r.trueCorners = int(L.corners.size());
    }
    if (clean) cleanNet(n, L, surf, h, r.cornersPlaced, band ? &r.twosTaken : nullptr, band);
    if (strips) {
        std::vector<int> rows;
        r.strips = stripBands(n, B, surf, h, rows);
    }
    n.links();
    if (const char* obj = std::getenv("DN_SDFBAND_OBJ")) {  // the net, for pictures while working on it
        static int count = 0;
        const std::string path = std::string(obj) + std::to_string(count++) + ".obj";
        if (FILE* f = std::fopen(path.c_str(), "w")) {
            for (const auto& p : n.pts) std::fprintf(f, "v %.5f %.5f %.5f\n", p.x, p.y, p.z);
            for (const auto& F : n.faces) {
                std::fprintf(f, "f");
                for (int v : F) std::fprintf(f, " %d", v + 1);
                std::fprintf(f, "\n");
            }
            for (const auto& e : n.creases) std::fprintf(f, "l %d %d\n", e.first + 1, e.second + 1);
            for (int c : n.corners) std::fprintf(f, "p %d\n", c + 1);
            std::fclose(f);
        }
    }

    // 4. The limit points onto the surface.
    SubDNet net;
    net.pts = n.pts, net.faces = n.faces, net.creases = n.creases, net.corners = n.corners;
    net.compact();
    if (clean) {
        const std::vector<ON_3dPoint> target = net.pts;
        const auto tf = Clock::now();
        fitLimitPoints(net, target, std::vector<char>(net.pts.size(), 1), 20, 1e-6 * size);
        r.fitSeconds = since(tf);
    }
    r.subd = subdOfNet(net, nullptr, &r.why);
    if (!r.subd && band) {
        // Card SDF-BAND: a net openNURBS does not take after this card's clean-up: made again the way SDF-CONV made it.
        if (const char* obj = std::getenv("DN_SDFBAND_OBJ")) {
            if (FILE* f = std::fopen((std::string(obj) + "_failed.obj").c_str(), "w")) {
                for (const auto& p : net.pts) std::fprintf(f, "v %.6f %.6f %.6f\n", p.x, p.y, p.z);
                for (const auto& F : net.faces) {
                    std::fprintf(f, "f");
                    for (int v : F) std::fprintf(f, " %d", v + 1);
                    std::fprintf(f, "\n");
                }
                for (const auto& e : net.creases) std::fprintf(f, "l %d %d\n", e.first + 1, e.second + 1);
                for (int c : net.corners) std::fprintf(f, "p %d\n", c + 1);
                std::fclose(f);
            }
        }
        if (std::getenv("DN_SDFCONV_DEBUG")) std::fprintf(stderr, "band net not taken: %s\n", r.why.c_str());
        SdfSubDSettings again = s;
        again.bandClean = false;
        SdfSubDResult r2 = sdfSubDOnce(mesh, source, again);
        r2.seconds = since(t0);
        return r2;
    }
    if (!r.subd) {
        // A net openNURBS does not take: QuadRemesh's own SubD (cleaned for it).
        best.pts = n.pts;
        r.subd = quadRemeshSubD(best, &r.why);
        if (!r.subd) return r;
    }

    // The numbers.
    Net m;
    m.pts = net.pts, m.faces = net.faces, m.creases = net.creases, m.corners = net.corners;
    m.links();
    r.faces = int(m.faces.size());
    for (const auto& F : m.faces) r.quads += F.size() == 4;
    r.creases = int(m.creases.size());
    r.corners = int(m.corners.size());
    r.genus = m.genus();
    std::vector<int> extra;
    for (size_t v = 0; v < m.pts.size(); ++v) {
        const size_t val = m.nb[v].size();
        if (val == 0 || val == 4 || (val == 3 && m.corners.count(int(v)))) continue;
        extra.push_back(int(v));
        bool nearCrease = m.creaseCount(int(v)) > 0;
        for (int w : m.nb[v]) nearCrease = nearCrease || m.creaseCount(w) > 0;
        r.extraordinaryOnCreases += nearCrease;
    }
    r.extraordinary = int(extra.size());
    const PartTopo topo = subdTopo(*r.subd);
    {
        const auto sx = sharpExtraordinary(topo, subdQuality(topo).extraordinary);
        r.extraordinarySharp = int(sx.size());
        if (std::getenv("DN_SDFCONV_DEBUG"))
            for (const auto& x : sx)
                std::fprintf(stderr, "sharp EP valence %d bend %.0f at %.1f %.1f %.1f\n", x.valence, x.bendDegrees, x.point.x, x.point.y,
                             x.point.z);
    }
    const LimitPoints lp = limitPoints(*r.subd);
    double sum = 0;
    for (size_t v = 0; v < lp.p.size(); ++v) {
        const double d = surf.nearest(lp.p[v]).distance;
        r.deviation = std::max(r.deviation, d), sum += d;
        if (v < m.pts.size() && m.creaseCount(int(v)) > 0 && !L.seg.empty()) {
            double off = 0;
            L.nearest(lp.p[v], -1, nullptr, &off);
            r.creaseOff = std::max(r.creaseOff, off);
        }
    }
    r.meanDeviation = lp.p.empty() ? 0 : sum / double(lp.p.size());
    {
        // Between the limit points too: the surface subdivided twice.
        const ON_Mesh sm = subdSurfaceMesh(*r.subd, 2);
        double ssum = 0;
        std::vector<std::pair<double, ON_3dPoint>> worst;
        for (int v = 0; v < sm.VertexCount(); ++v) {
            const ON_3dPoint p = sm.Vertex(v);
            const double d = surf.nearest(p).distance;
            r.surfaceDeviation = std::max(r.surfaceDeviation, d), ssum += d;
            if (d > 0.003 * size) worst.push_back({d, p});
        }
        r.meanSurfaceDeviation = sm.VertexCount() ? ssum / sm.VertexCount() : 0;
        if (std::getenv("DN_SDFCONV_DEBUG")) {
            std::sort(worst.begin(), worst.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < worst.size() && i < 40; i += 3)
                std::fprintf(stderr, "off surface %.2f at %.1f %.1f %.1f\n", worst[i].first, worst[i].second.x, worst[i].second.y,
                             worst[i].second.z);
        }
    }
    for (const auto& F : m.faces) {
        if (F.size() != 4) continue;
        double lo = 1e300, hi = 0, minAngle = 180;
        for (size_t k = 0; k < 4; ++k) {
            const ON_3dPoint a = m.pts[size_t(F[(k + 3) % 4])], b = m.pts[size_t(F[k])], c = m.pts[size_t(F[(k + 1) % 4])];
            const double l = b.DistanceTo(c);
            lo = std::min(lo, l), hi = std::max(hi, l);
            ON_3dVector u = a - b, w = c - b;
            if (u.Unitize() && w.Unitize()) minAngle = std::min(minAngle, std::acos(std::clamp(u * w, -1.0, 1.0)) * 180 / ON_PI);
        }
        if (minAngle < 30 || hi > 4 * lo) {
            ++r.thinFaces;
            if (std::getenv("DN_SDFCONV_DEBUG")) {
                ON_3dPoint c(0, 0, 0);
                int nc = 0;
                for (int v : F) c += m.pts[size_t(v)], nc += m.creaseCount(v) > 0;
                c = c / 4;
                std::fprintf(stderr, "thin quad at %.2f %.2f %.2f angle %.0f ratio %.1f creased pts %d\n", c.x, c.y, c.z, minAngle,
                             hi / std::max(lo, 1e-12), nc);
            }
        }
    }
    bandNumbers(r, m, B, surf, L, *r.subd, h);
    r.seconds = since(t0);
    return r;
}

}  // namespace

}  // namespace dn
