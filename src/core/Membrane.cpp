// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Membrane.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <numeric>
#include <unordered_map>

#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"

namespace dn {

namespace {

using Key = std::pair<int, int>;
constexpr Key kNone{-1, -1};

std::uint64_t pack(int a, int b)
{
    if (a > b) std::swap(a, b);
    return std::uint64_t(std::uint32_t(a)) << 32 | std::uint32_t(b);
}

int rootOf(std::vector<int>& p, int i)
{
    while (p[size_t(i)] != i) i = p[size_t(i)] = p[size_t(p[size_t(i)])];
    return i;
}

double quadArea(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    return 0.5 * (ON_CrossProduct(b - a, c - a).Length() + ON_CrossProduct(c - a, d - a).Length());
}

// ---- the cage with its cuts opened and its holes taken out

struct Piece {
    std::array<int, 4> q;
    int face = 0;                                // the cage face it is of
    std::array<std::array<double, 2>, 4> uv{};   // its corners there
    std::array<Key, 4> side{kNone, kNone, kNone, kNone};  // the cage edge along side k, from q[k] to q[k+1]: (from, to)
    std::array<char, 4> loose{0, 0, 0, 0};       // side k is cut open
    std::array<char, 4> crease{0, 0, 0, 0};      // side k is held along: a crease of the smooth shape
};

struct Opened {
    std::vector<ON_3dPoint> pts;
    std::vector<Piece> pieces;
};

// The cage's faces with the points along its cuts doubled (the new ones added to `pts`), where the faces round a point
// fall apart there: not at the ends of a cut inside the cloth.
std::vector<std::array<int, 4>> partedAtCuts(const MembraneModel& m, std::vector<ON_3dPoint>& pts)
{
    const int nf = int(m.faces.size());
    auto cut = [&](int a, int b) { return a != b && m.cuts.count(MembraneModel::key(a, b)); };
    std::vector<std::array<int, 4>> at = m.faces;
    if (!m.cuts.empty()) {
        std::map<int, std::vector<int>> round;  // the faces at each point of a cut
        for (const auto& [a, b] : m.cuts) round[a], round[b];
        for (int f = 0; f < nf; ++f)
            for (int k = 0; k < 4; ++k)
                if (const auto it = round.find(m.faces[size_t(f)][size_t(k)]); it != round.end() && (it->second.empty() || it->second.back() != f)) it->second.push_back(f);
        for (const auto& [p, faces] : round) {
            // The faces round it fall into groups that still share an edge there; each group after the first has a point of its own.
            std::vector<int> group(faces.size());
            std::iota(group.begin(), group.end(), 0);
            std::map<Key, int> first;
            for (size_t i = 0; i < faces.size(); ++i)
                for (int k = 0; k < 4; ++k) {
                    const int a = m.faces[size_t(faces[i])][size_t(k)], b = m.faces[size_t(faces[i])][size_t((k + 1) % 4)];
                    if (a == b || (a != p && b != p) || cut(a, b)) continue;
                    const auto [it, fresh] = first.emplace(MembraneModel::key(a, b), int(i));
                    if (!fresh) group[size_t(rootOf(group, int(i)))] = rootOf(group, it->second);
                }
            std::map<int, int> own;
            for (size_t i = 0; i < faces.size(); ++i) {
                const int g = rootOf(group, int(i));
                if (!own.count(g)) {
                    own[g] = own.empty() ? p : int(pts.size());
                    if (own[g] != p) pts.push_back(m.points[size_t(p)]);
                }
                for (int k = 0; k < 4; ++k)
                    if (m.faces[size_t(faces[i])][size_t(k)] == p) at[size_t(faces[i])][size_t(k)] = own[g];
            }
        }
    }
    return at;
}

constexpr std::array<std::array<double, 2>, 4> kWhole{{{0, 0}, {1, 0}, {1, 1}, {0, 1}}};

// What is left of the faces with holes: a strip along each side. Holes in faces side by side are one opening (joinHoles):
// no strip between them, and at a point where the opening turns round another face a piece in its corner. The new points
// are added to `pts`; `at`: the faces' points (apart where they are cut).
struct HoleCutter {
    const MembraneModel& m;
    const std::vector<std::array<int, 4>>& at;
    std::vector<ON_3dPoint>& pts;
    double largest;  // sizes are no more than this, in percent
    std::map<Key, int> uses, holed;   // of each cage edge: its faces, and those of them with holes
    std::map<int, int> faces, open;   // of each cage point: its faces, and those with holes
    std::set<int> rim;                // cage points on an open edge
    std::map<Key, double> in;         // how far in from a point along a shared side, the same for both faces
    std::map<Key, int> along;         // the new point there (by the faces' own points)

    HoleCutter(const MembraneModel& model, const std::vector<std::array<int, 4>>& a, std::vector<ON_3dPoint>& p, double most) : m(model), at(a), pts(p), largest(most)
    {
        if (m.holes.empty()) return;
        for (size_t f = 0; f < m.faces.size(); ++f) {
            const auto h = m.holes.find(int(f));
            for (size_t k = 0; k < 4; ++k) {
                const int v = m.faces[f][k], w = m.faces[f][(k + 1) % 4];
                if (v == w) continue;
                const Key e = MembraneModel::key(v, w);
                ++uses[e], ++faces[v];
                if (h == m.holes.end()) continue;
                ++holed[e], ++open[v];
                if (h->second < largest) in[e] = std::max(in[e], inset(h->second));
            }
        }
        for (const auto& [e, n] : uses)
            if (n == 1) rim.insert(e.first), rim.insert(e.second);
    }
    double inset(double size) const { return 0.5 - std::clamp(size, 2.0, 98.0) / 200; }
    bool shared(int f, int k) const
    {
        if (!m.joinHoles) return false;
        const auto& F = m.faces[size_t(f)];
        const auto it = holed.find(MembraneModel::key(F[size_t(k)], F[size_t((k + 1) % 4)]));
        return it != holed.end() && it->second == 2;
    }
    std::vector<Piece> pieces(int f, double size)
    {
        std::vector<Piece> out;
        const auto& F = m.faces[size_t(f)];
        const auto& q = at[size_t(f)];
        std::vector<int> side;  // those there are: a triangle has three
        for (int k = 0; k < 4; ++k)
            if (F[size_t(k)] != F[size_t((k + 1) % 4)]) side.push_back(k);
        const size_t n = side.size();
        if (n < 3) return out;
        using UV = std::array<double, 2>;
        auto place = [&](const UV& a) {
            return ON_3dPoint((1 - a[0]) * (1 - a[1]) * pts[size_t(q[0])] + a[0] * (1 - a[1]) * pts[size_t(q[1])] + a[0] * a[1] * pts[size_t(q[2])] + (1 - a[0]) * a[1] * pts[size_t(q[3])]);
        };
        const double own = inset(size);
        std::vector<std::pair<int, UV>> middle(n, {-1, UV{}});
        auto diagonal = [&](size_t i) {  // in from the corner where side i begins
            auto& [p, uv] = middle[i];
            if (p >= 0) return middle[i];
            const UV &a = kWhole[size_t(side[i])], &b = kWhole[size_t((side[(i + n - 1) % n] + 1) % 4)];
            for (size_t c = 0; c < 2; ++c) uv[c] = 0.5 + ((a[c] + b[c]) / 2 - 0.5) * (1 - 2 * own);
            p = int(pts.size());
            pts.push_back(place(uv));
            return middle[i];
        };
        // On side i, in from its beginning or its end.
        auto on = [&](size_t i, bool end) {
            const size_t k = size_t(side[i]), l = (k + 1) % 4;
            const double t = in[MembraneModel::key(F[k], F[l])];
            const UV &a = kWhole[end ? l : k], &b = kWhole[end ? k : l];
            const UV uv{(1 - t) * a[0] + t * b[0], (1 - t) * a[1] + t * b[1]};
            const auto [it, fresh] = along.emplace(Key{q[end ? l : k], q[end ? k : l]}, int(pts.size()));
            if (fresh) pts.push_back(place(uv));
            return std::pair<int, UV>{it->second, uv};
        };
        for (size_t i = 0; i < n; ++i) {
            const size_t k = size_t(side[i]), l = (k + 1) % 4, next = (i + 1) % n, prev = (i + n - 1) % n;
            Piece s;
            s.face = f;
            if (!shared(f, side[i])) {
                const auto a = shared(f, side[prev]) ? on(prev, true) : diagonal(i);
                const auto b = shared(f, side[next]) ? on(next, false) : diagonal(next);
                s.q = {q[k], q[l], b.first, a.first};
                s.uv = {kWhole[k], kWhole[l], b.second, a.second};
                s.side[0] = {F[k], F[l]};
                s.loose[0] = m.cuts.count(MembraneModel::key(F[k], F[l])) > 0;
                s.crease[0] = m.fixedEdges.count(MembraneModel::key(F[k], F[l])) > 0;
                out.push_back(s);
            } else if (shared(f, side[prev]) && (rim.count(F[k]) || open[F[k]] < faces[F[k]])) {
                const auto a = on(i, false), c = diagonal(i), b = on(prev, true);
                s.q = {q[k], a.first, c.first, b.first};
                s.uv = {kWhole[k], a.second, c.second, b.second};
                out.push_back(s);
            }
        }
        return out;
    }
};

Opened open(const MembraneModel& m)
{
    Opened o;
    o.pts = m.points;
    const int nf = int(m.faces.size());
    auto cut = [&](int a, int b) { return a != b && m.cuts.count(MembraneModel::key(a, b)); };
    const std::vector<std::array<int, 4>> at = partedAtCuts(m, o.pts);
    HoleCutter holes(m, at, o.pts, 99);
    for (int f = 0; f < nf; ++f) {
        Piece p;
        p.q = at[size_t(f)], p.face = f, p.uv = kWhole;
        for (int k = 0; k < 4; ++k) {
            const int a = m.faces[size_t(f)][size_t(k)], b = m.faces[size_t(f)][size_t((k + 1) % 4)];
            if (a != b) p.side[size_t(k)] = {a, b};
            p.loose[size_t(k)] = cut(a, b);
            p.crease[size_t(k)] = a != b && m.fixedEdges.count(MembraneModel::key(a, b)) > 0;
        }
        const auto h = m.holes.find(f);
        if (h == m.holes.end()) {
            o.pieces.push_back(p);
            continue;
        }
        if (h->second >= 99) continue;
        for (const Piece& q : holes.pieces(f, h->second)) o.pieces.push_back(q);
    }
    return o;
}

// ---- each piece divided n ways

struct Grid {
    int n = 1;
    std::vector<ON_3dPoint> rest, x;
    std::vector<std::vector<int>> at;  // per piece: (n + 1) x (n + 1) points, u fastest
    std::vector<std::array<int, 4>> from;  // of the points the last division added: those each is the middle of (-1: fewer)
    int id(size_t p, int i, int j) const { return at[p][size_t(j * (n + 1) + i)]; }
};

Grid first(const Opened& o)
{
    Grid g;
    g.rest = g.x = o.pts;
    for (const Piece& p : o.pieces) g.at.push_back({p.q[0], p.q[1], p.q[3], p.q[2]});
    return g;
}

// Every cell in four. `smooth`: the drawn shape as a SubD's next division has it.
Grid divided(const Grid& g, const Opened& o, bool smooth)
{
    Grid r;
    r.n = 2 * g.n;
    r.rest = g.rest, r.x = g.x;
    struct Edge {
        int a, b, mid, faces = 0;
        bool crease = false;
        ON_3dPoint sum = ON_3dPoint::Origin;
    };
    std::vector<Edge> edges;
    std::unordered_map<std::uint64_t, int> of;
    auto point = [&](const ON_3dPoint& rest, const ON_3dPoint& x, const std::array<int, 4>& from) {
        r.rest.push_back(rest), r.x.push_back(x), r.from.push_back(from);
        return int(r.rest.size()) - 1;
    };
    auto middle = [&](int a, int b, bool own, const ON_3dPoint& c, bool crease) {
        if (a == b) return a;
        int e = -1;
        if (!own)
            if (const auto it = of.find(pack(a, b)); it != of.end()) e = it->second;
        if (e < 0) {
            e = int(edges.size());
            edges.push_back({a, b, point((g.rest[size_t(a)] + g.rest[size_t(b)]) / 2, (g.x[size_t(a)] + g.x[size_t(b)]) / 2, {a, b, -1, -1})});
            if (!own) of[pack(a, b)] = e;
        }
        ++edges[size_t(e)].faces;
        edges[size_t(e)].sum += c;
        edges[size_t(e)].crease |= crease;
        return edges[size_t(e)].mid;
    };
    const size_t old = g.rest.size();
    std::vector<ON_3dPoint> faceSum(old, ON_3dPoint::Origin);
    std::vector<int> faceCount(old, 0);
    for (size_t p = 0; p < g.at.size(); ++p) {
        std::vector<int> G(size_t((r.n + 1) * (r.n + 1)), -1);
        auto set = [&](int i, int j, int v) { G[size_t(j * (r.n + 1) + i)] = v; };
        for (int j = 0; j <= g.n; ++j)
            for (int i = 0; i <= g.n; ++i) set(2 * i, 2 * j, g.id(p, i, j));
        const bool whole = g.n == 1;
        for (int j = 0; j < g.n; ++j)
            for (int i = 0; i < g.n; ++i) {
                const int a = g.id(p, i, j), b = g.id(p, i + 1, j), c = g.id(p, i + 1, j + 1), d = g.id(p, i, j + 1);
                int k = 0;
                std::array<int, 4> from{-1, -1, -1, -1};
                ON_3dPoint s = ON_3dPoint::Origin, sx = ON_3dPoint::Origin;
                const int q[4] = {a, b, c, d};
                for (int t = 0; t < 4; ++t)
                    if (q[t] != q[(t + 1) % 4]) s += g.rest[size_t(q[t])], sx += g.x[size_t(q[t])], from[size_t(k++)] = q[t];
                s = s / std::max(1, k), sx = sx / std::max(1, k);
                for (int t = 0; t < 4; ++t)
                    if (q[t] != q[(t + 1) % 4]) faceSum[size_t(q[t])] += s, ++faceCount[size_t(q[t])];
                set(2 * i + 1, 2 * j + 1, point(s, sx, from));
                const auto& L = o.pieces[p].loose;
                const auto& C = o.pieces[p].crease;
                set(2 * i + 1, 2 * j, middle(a, b, whole && L[0], s, j == 0 && C[0]));
                set(2 * i + 2, 2 * j + 1, middle(b, c, whole && L[1], s, i == g.n - 1 && C[1]));
                set(2 * i + 1, 2 * j + 2, middle(c, d, whole && L[2], s, j == g.n - 1 && C[2]));
                set(2 * i, 2 * j + 1, middle(d, a, whole && L[3], s, i == 0 && C[3]));
            }
        r.at.push_back(std::move(G));
    }
    if (!smooth) return r;
    std::vector<ON_3dPoint> edgeSum(old, ON_3dPoint::Origin), rimSum(old, ON_3dPoint::Origin), creaseSum(old, ON_3dPoint::Origin);
    std::vector<int> edgeCount(old, 0), rimCount(old, 0), creaseCount(old, 0);
    for (const Edge& e : edges) {
        const ON_3dPoint m = (g.rest[size_t(e.a)] + g.rest[size_t(e.b)]) / 2;
        for (int v : {e.a, e.b}) {
            edgeSum[size_t(v)] += m, ++edgeCount[size_t(v)];
            if (e.faces != 2) rimSum[size_t(v)] += m, ++rimCount[size_t(v)];
            else if (e.crease) creaseSum[size_t(v)] += m, ++creaseCount[size_t(v)];
        }
        if (e.faces == 2 && !e.crease) r.rest[size_t(e.mid)] = m / 2 + e.sum / 4;
    }
    for (size_t v = 0; v < old; ++v) {
        if (faceCount[v] < 2) continue;  // a corner, or not used
        const double n = faceCount[v];
        if (rimCount[v] == 2) r.rest[v] = g.rest[v] / 2 + rimSum[v] / 4;
        else if (rimCount[v] == 0 && creaseCount[v] == 2) r.rest[v] = g.rest[v] / 2 + creaseSum[v] / 4;
        else if (rimCount[v] == 0 && creaseCount[v] < 2 && n >= 3) r.rest[v] = (faceSum[v] / n + 2 * (edgeSum[v] / edgeCount[v]) + (n - 3) * g.rest[v]) / n;
    }
    return r;
}

std::array<double, 2> uvAt(const Piece& p, double s, double t)
{
    std::array<double, 2> r;
    for (size_t k = 0; k < 2; ++k) r[k] = (1 - s) * (1 - t) * p.uv[0][k] + s * (1 - t) * p.uv[1][k] + s * t * p.uv[2][k] + (1 - s) * t * p.uv[3][k];
    return r;
}

// ---- what is held, and where

ON_3dPoint onCurve(const std::vector<ON_3dPoint>& c, double t, size_t& i, double& f)
{
    const double at = std::clamp(t, 0.0, 1.0) * double(c.size() - 1);
    i = std::min(size_t(at), c.size() - 2), f = at - double(i);
    return (1 - f) * c[i] + f * c[i + 1];
}

// Point `i` along side k of a piece (from its corner k), `row` rows in.
int sideNode(const Grid& g, size_t p, int k, int i, int row)
{
    const int n = g.n;
    switch (k) {
    case 0: return g.id(p, i, row);
    case 1: return g.id(p, n - row, i);
    case 2: return g.id(p, n - i, n - row);
    default: return g.id(p, row, n - i);
    }
}

void hold(const MembraneModel& m, const Opened& o, const Grid& g, std::vector<ON_3dPoint>& x, std::vector<char>& held, MembraneShape& out)
{
    std::vector<int>& anchorPoint = out.anchorPoint;
    out.seamColumns.assign(m.seams.size(), {});
    held.assign(g.rest.size(), 0);
    const int n = g.n;
    // An anchor at a cage corner carries the held edges that end there.
    std::map<int, ON_3dVector> moved;
    for (const MembraneAnchor& a : m.anchors) {
        if (a.face < 0 || a.face >= int(m.faces.size())) continue;
        const bool u0 = a.u < 1e-6, u1 = a.u > 1 - 1e-6, v0 = a.v < 1e-6, v1 = a.v > 1 - 1e-6;
        if ((u0 || u1) && (v0 || v1)) {
            const int p = m.faces[size_t(a.face)][size_t(v0 ? (u0 ? 0 : 1) : (u0 ? 3 : 2))];
            moved[p] = a.at - m.points[size_t(p)];
        }
    }
    for (size_t p = 0; p < o.pieces.size(); ++p)
        for (int k = 0; k < 4; ++k) {
            const Key e = o.pieces[p].side[size_t(k)];
            if (e == kNone) continue;
            if (const auto it = m.fixedEdges.find(MembraneModel::key(e.first, e.second)); it != m.fixedEdges.end()) {
                auto end = [&](int v) {
                    const auto a = moved.find(v);
                    return a != moved.end() ? a->second : v == it->first.first ? it->second.first : it->second.second;
                };
                const ON_3dVector d0 = end(e.first), d1 = end(e.second);
                for (int i = 0; i <= n; ++i) {
                    const int v = sideNode(g, p, k, i, 0);
                    const double t = double(i) / n;
                    held[size_t(v)] = 1;
                    x[size_t(v)] = g.rest[size_t(v)] + (1 - t) * d0 + t * d1;
                }
            }
        }
    for (size_t S = 0; S < m.seams.size(); ++S) {
        const MembraneSeam& s = m.seams[S];
        if (s.chain.size() < 2 || s.curve.size() < 2) continue;
        std::map<Key, std::pair<double, double>> part;  // a cage edge (either way) -> its stretch of the curve
        std::vector<int> c = s.chain;
        if (s.closed) c.push_back(c.front());
        double all = 0, at = 0;
        for (size_t i = 0; i + 1 < c.size(); ++i) all += m.points[size_t(c[i])].DistanceTo(m.points[size_t(c[i + 1])]);
        if (!(all > 0)) continue;
        for (size_t i = 0; i + 1 < c.size(); ++i) {
            const double to = at + m.points[size_t(c[i])].DistanceTo(m.points[size_t(c[i + 1])]);
            part[{c[i], c[i + 1]}] = {at / all, to / all};
            part[{c[i + 1], c[i]}] = {to / all, at / all};
            at = to;
        }
        std::map<long long, std::vector<int>> columns;  // by the place along the curve
        for (size_t p = 0; p < o.pieces.size(); ++p)
            for (int k = 0; k < 4; ++k) {
                const auto it = part.find(o.pieces[p].side[size_t(k)]);
                if (it == part.end()) continue;
                for (int i = 0; i <= n; ++i) {
                    const double t = it->second.first + (it->second.second - it->second.first) * i / n;
                    const int v = sideNode(g, p, k, i, 0);
                    size_t j = 0;
                    double f = 0;
                    held[size_t(v)] = 1;
                    x[size_t(v)] = onCurve(s.curve, t, j, f);
                    if (s.closed && t > 1 - 1e-9) continue;
                    auto& col = columns[std::llround(t * 1e9)];
                    if (!col.empty()) continue;
                    for (int row = 0; row <= n; ++row) col.push_back(sideNode(g, p, k, i, row));
                }
            }
        for (auto& [t, col] : columns) out.seamColumns[S].push_back(std::move(col));
    }
    anchorPoint.assign(m.anchors.size(), -1);
    for (size_t a = 0; a < m.anchors.size(); ++a) {
        double best = 1e300;
        for (size_t p = 0; p < o.pieces.size(); ++p) {
            if (o.pieces[p].face != m.anchors[a].face) continue;
            for (int j = 0; j <= n; ++j)
                for (int i = 0; i <= n; ++i) {
                    const auto uv = uvAt(o.pieces[p], double(i) / n, double(j) / n);
                    const double du = uv[0] - m.anchors[a].u, dv = uv[1] - m.anchors[a].v, d = du * du + dv * dv;
                    if (d < best - 1e-12) best = d, anchorPoint[a] = g.id(p, i, j);
                }
        }
        // A place whose face was taken out whole: the same cage corner on a neighbour.
        if (anchorPoint[a] < 0) {
            const MembraneAnchor& A = m.anchors[a];
            if (A.face < 0 || A.face >= int(m.faces.size())) continue;
            const int c = m.faces[size_t(A.face)][size_t(A.v < 0.5 ? (A.u < 0.5 ? 0 : 1) : (A.u < 0.5 ? 3 : 2))];
            if ((std::abs(A.u - 0.5) < 0.499) || (std::abs(A.v - 0.5) < 0.499)) continue;
            for (size_t p = 0; p < o.pieces.size() && anchorPoint[a] < 0; ++p)
                for (int k = 0; k < 4; ++k)
                    if (m.faces[size_t(o.pieces[p].face)][size_t(k)] == c)
                        for (int q = 0; q < 4; ++q)
                            if (o.pieces[p].uv[size_t(q)] == std::array<double, 2>{double(k == 1 || k == 2), double(k >= 2)}) anchorPoint[a] = o.pieces[p].q[size_t(q)];
        }
        if (anchorPoint[a] >= 0) held[size_t(anchorPoint[a])] = 1, x[size_t(anchorPoint[a])] = m.anchors[a].at;
    }
}

// ---- the balance

struct Spring {
    int a, b;
    double rest, w;
    bool rim = false;
};

struct Cloth {
    std::vector<Spring> springs;
    std::vector<Key> rim;
    double size = 0;  // the square root of its drawn area
};

std::vector<std::array<int, 4>> cells(const Grid& g)
{
    std::vector<std::array<int, 4>> out;
    for (size_t p = 0; p < g.at.size(); ++p)
        for (int j = 0; j < g.n; ++j)
            for (int i = 0; i < g.n; ++i) out.push_back({g.id(p, i, j), g.id(p, i + 1, j), g.id(p, i + 1, j + 1), g.id(p, i, j + 1)});
    return out;
}

Cloth clothOf(const Grid& g)
{
    Cloth c;
    struct Side {
        int a, b, faces = 0;
        double area = 0;
    };
    std::unordered_map<std::uint64_t, int> of;
    std::vector<Side> sides;
    double all = 0;
    auto len = [&](int a, int b) { return g.rest[size_t(a)].DistanceTo(g.rest[size_t(b)]); };
    for (const auto& q : cells(g)) {
        const double A = quadArea(g.rest[size_t(q[0])], g.rest[size_t(q[1])], g.rest[size_t(q[2])], g.rest[size_t(q[3])]);
        all += A;
        for (int k = 0; k < 4; ++k) {
            const int a = q[size_t(k)], b = q[size_t((k + 1) % 4)];
            if (a == b) continue;
            const auto [it, fresh] = of.emplace(pack(a, b), int(sides.size()));
            if (fresh) sides.push_back({a, b});
            ++sides[size_t(it->second)].faces, sides[size_t(it->second)].area += A / 2;
        }
        for (int k = 0; k < 2; ++k) {
            const int a = q[size_t(k)], b = q[size_t(k + 2)];
            if (a == b || q[0] == q[1] || q[1] == q[2] || q[2] == q[3] || q[3] == q[0]) continue;
            if (const double l = len(a, b); l > 0) c.springs.push_back({a, b, l, std::min(A / (l * l), 4.0)});
        }
    }
    c.size = std::sqrt(all);
    const double tiny = 1e-9 * c.size;
    for (const Side& s : sides) {
        const double l = len(s.a, s.b);
        const bool rim = s.faces == 1;
        if (l > tiny) c.springs.push_back({s.a, s.b, l, std::clamp(s.area / (l * l), 0.02, 20.0), rim});
        if (rim) c.rim.push_back({s.a, s.b});
    }
    return c;
}

// The library's own points add and multiply through a call each, which in the loops below is most of the time.
struct V3 {
    double x = 0, y = 0, z = 0;
    V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator/(double k) const { return {x / k, y / k, z / k}; }
    double operator*(const V3& o) const { return x * o.x + y * o.y + z * o.z; }
    V3& operator+=(const V3& o) { x += o.x, y += o.y, z += o.z; return *this; }
    V3& operator-=(const V3& o) { x -= o.x, y -= o.y, z -= o.z; return *this; }
    double squared() const { return x * x + y * y + z * z; }
};
V3 operator*(double k, const V3& v) { return {k * v.x, k * v.y, k * v.z}; }

struct Block {
    double xx = 0, yy = 0, zz = 0, xy = 0, xz = 0, yz = 0;
    Block& operator+=(const Block& o) { xx += o.xx, yy += o.yy, zz += o.zz, xy += o.xy, xz += o.xz, yz += o.yz; return *this; }
    Block times(double k) const { return {k * xx, k * yy, k * zz, k * xy, k * xz, k * yz}; }
    Block inverse() const  // nothing for one that has none
    {
        const double A = yy * zz - yz * yz, C = xz * yz - xy * zz, D = xy * yz - xz * yy, det = xx * A + xy * C + xz * D;
        if (!(det > 0)) return {};
        return {A / det, (xx * zz - xz * xz) / det, (xx * yy - xy * xy) / det, C / det, D / det, (xy * xz - xx * yz) / det};
    }
    V3 operator*(const V3& v) const { return {xx * v.x + xy * v.y + xz * v.z, xy * v.x + yy * v.y + yz * v.z, xz * v.x + yz * v.y + zz * v.z}; }
};

// The cloth's balance: the least energy of its sides and cross-lines, each a spring that only pulls (slack when shorter
// than its own size), pushes once it is as narrow as it may get, and along the rim is drawn by a cable besides. Newton's
// steps, each solved by conjugate gradients led by the points' own 3 x 3 blocks on every coarser net as well (`nets`, the
// cloth's own last), so a pull reaches across the cloth at once; and never past a lower place.
void balance(const Cloth& c, const Grid* nets, size_t levels, const MembraneSettings& set, const std::vector<char>& held, std::vector<ON_3dPoint>& points, int rounds, double stop, int* steps)
{
    const size_t n = points.size(), m = c.springs.size();
    std::vector<V3> x(n), to(n);
    for (size_t i = 0; i < n; ++i) x[i] = {points[i].x, points[i].y, points[i].z};
    const double own = 1 - std::clamp(set.elasticity, 0.0, 100.0) / 100, neck = 1.1 * std::clamp(set.neck, 0.0, 100.0) / 100;
    const double pull = std::max(0.0, set.tightness) / 100 * c.size / 2;
    constexpr double kPush = 4, kSlack = 0.02;  // the push at the neck, and what keeps a slack place from running off
    auto energy = [&](const std::vector<V3>& at) {
        double e = 0;
        for (const Spring& s : c.springs) {
            const double l2 = (at[size_t(s.a)] - at[size_t(s.b)]).squared(), l = std::sqrt(l2);
            if (const double d = l - own * s.rest; d > 0) e += s.w * d * d;
            if (const double d = neck * s.rest - l; d > 0) e += kPush * s.w * d * d;
            if (s.rim && pull > 0) e += pull / s.rest * l2;
        }
        return e / 2;
    };
    std::vector<double> even(m);             // of each spring: its stiffness every way, and more along it:
    std::vector<V3> along(m);       // times its direction, the root of that
    std::vector<std::vector<Block>> diag(levels), inv(levels);
    std::vector<std::vector<V3>> sum(levels);  // what is left over, gathered on each net
    for (size_t l = 0; l < levels; ++l) diag[l].resize(nets[l].rest.size()), inv[l].resize(nets[l].rest.size()), sum[l].resize(nets[l].rest.size());
    std::vector<V3> r(n), z(n), p(n), q(n), d(n);
    const size_t fine = levels - 1;
    auto parents = [](const std::array<int, 4>& f) { return f[2] < 0 ? 2 : f[3] < 0 ? 3 : 4; };
    auto lead = [&] {  // z from r
        sum[fine] = r;
        for (size_t l = fine; l > 0; --l) {
            const size_t old = sum[l - 1].size();
            std::copy_n(sum[l].begin(), old, sum[l - 1].begin());
            for (size_t i = old; i < sum[l].size(); ++i) {
                const auto& f = nets[l].from[i - old];
                const int k = parents(f);
                const V3 part = sum[l][i] / k;
                for (int j = 0; j < k; ++j) sum[l - 1][size_t(f[size_t(j)])] += part;
            }
        }
        for (size_t i = 0; i < sum[0].size(); ++i) z[i] = inv[0][i] * sum[0][i];
        for (size_t l = 1; l <= fine; ++l) {
            const size_t old = sum[l - 1].size();
            for (size_t i = old; i < sum[l].size(); ++i) {
                const auto& f = nets[l].from[i - old];
                const int k = parents(f);
                z[i] = V3{};
                for (int j = 0; j < k; ++j) z[i] += z[size_t(f[size_t(j)])];
                z[i] = z[i] / k;
            }
            for (size_t i = 0; i < sum[l].size(); ++i) z[i] += inv[l][i] * sum[l][i];
        }
        for (size_t i = 0; i < n; ++i)
            if (held[i]) z[i] = V3{};
    };
    double now = energy(x);
    for (int round = 0; round < rounds; ++round) {
        std::fill(diag[fine].begin(), diag[fine].end(), Block{});
        std::fill(r.begin(), r.end(), V3{});
        for (size_t i = 0; i < m; ++i) {
            const Spring& s = c.springs[i];
            const V3 v = x[size_t(s.a)] - x[size_t(s.b)];
            const double l = std::sqrt(v.squared()), tiny = 1e-9 * s.rest;
            double f = 0, all = 0, axis = 0;  // the force along it over its length; its stiffness
            if (const double e = l - own * s.rest; e > 0) {
                const double k = l > tiny ? e / l : 1;
                f += s.w * k, all += s.w * k, axis += s.w * (1 - k);
            } else {
                all += kSlack * s.w;
            }
            if (const double e = neck * s.rest - l; e > 0) {
                if (l > tiny) f -= kPush * s.w * e / l, axis += kPush * s.w;
                else all += kPush * s.w;
            }
            if (s.rim && pull > 0) f += pull / s.rest, all += pull / s.rest;
            r[size_t(s.a)] -= f * v, r[size_t(s.b)] += f * v;
            even[i] = all;
            along[i] = l > tiny ? std::sqrt(axis) / l * v : V3{};
            const V3& u = along[i];
            for (int e : {s.a, s.b}) {
                Block& B = diag[fine][size_t(e)];
                B.xx += all + u.x * u.x, B.yy += all + u.y * u.y, B.zz += all + u.z * u.z;
                B.xy += u.x * u.y, B.xz += u.x * u.z, B.yz += u.y * u.z;
            }
        }
        std::vector<double> share;
        for (size_t l = fine; l > 0; --l) {  // a coarser net's blocks: the mean of those round each point
            const size_t old = diag[l - 1].size();
            std::copy_n(diag[l].begin(), old, diag[l - 1].begin());
            share.assign(old, 1);
            for (size_t i = old; i < diag[l].size(); ++i) {
                const auto& f = nets[l].from[i - old];
                const int k = parents(f);
                const Block part = diag[l][i].times(1.0 / k);
                for (int j = 0; j < k; ++j) diag[l - 1][size_t(f[size_t(j)])] += part, share[size_t(f[size_t(j)])] += 1.0 / k;
            }
            for (size_t i = 0; i < old; ++i) diag[l - 1][i] = diag[l - 1][i].times(1 / share[i]);
        }
        for (size_t l = 0; l <= fine; ++l)
            for (size_t i = 0; i < diag[l].size(); ++i) inv[l][i] = held[i] ? Block{} : diag[l][i].inverse();
        for (size_t i = 0; i < n; ++i) {
            d[i] = V3{};
            if (held[i]) r[i] = V3{};
        }
        lead();
        p = z;
        double rz = 0;
        for (size_t i = 0; i < n; ++i) rz += r[i] * z[i];
        if (!(rz > 0)) break;
        const double r0 = rz;
        double down = 0;  // how fast the energy goes down that way
        for (int it = 0; it < 200 && rz > 1e-3 * r0; ++it) {
            std::fill(q.begin(), q.end(), V3{});
            for (size_t i = 0; i < m; ++i) {
                const Spring& s = c.springs[i];
                const V3 e = p[size_t(s.a)] - p[size_t(s.b)], g = even[i] * e + (along[i] * e) * along[i];
                q[size_t(s.a)] += g, q[size_t(s.b)] -= g;
            }
            double pq = 0;
            for (size_t i = 0; i < n; ++i)
                if (!held[i]) pq += p[i] * q[i];
            if (!(pq > 0)) break;
            const double a = rz / pq;
            down += a * rz;
            double next = 0;
            for (size_t i = 0; i < n; ++i) {
                if (held[i]) continue;
                d[i] += a * p[i], r[i] -= a * q[i];
            }
            lead();
            for (size_t i = 0; i < n; ++i) next += r[i] * z[i];
            const double beta = next / rz;
            rz = next;
            for (size_t i = 0; i < n; ++i)
                if (!held[i]) p[i] = z[i] + beta * p[i];
        }
        double most = 0, t = 1;
        for (size_t i = 0; i < n; ++i) most = std::max(most, d[i].squared());
        most = std::sqrt(most);
        bool lower = false;
        for (int half = 0; half < 12 && !lower; ++half, t /= 2) {
            for (size_t i = 0; i < n; ++i) to[i] = x[i] + t * d[i];
            const double e = energy(to);
            if (e <= now - 1e-4 * t * down) lower = true, now = e, x.swap(to), most *= t;
        }
        if (steps) ++*steps;
        // (`t` was halved once more; a short step says nothing about how near the place is.)
        if (!lower || (most < stop && t > 0.1)) break;
    }
    for (size_t i = 0; i < n; ++i) points[i] = ON_3dPoint(x[i].x, x[i].y, x[i].z);
}

// Beside a seam the cloth bends over from the neighbour's surface to its own way, smooth at both ends of the bend.
void bend(const MembraneModel& m, const MembraneShape& s, const std::vector<char>& held, std::vector<ON_3dPoint>& x)
{
    const std::vector<ON_3dPoint> was = x;
    for (size_t S = 0; S < m.seams.size(); ++S) {
        const MembraneSeam& seam = m.seams[S];
        const auto& cols = s.seamColumns[S];
        if (cols.empty() || cols[0].size() < 3 || !(seam.width > 0) || seam.across.size() != seam.curve.size()) continue;
        const int n = int(cols[0].size()) - 1;
        auto free = [&](const std::vector<int>& c) { return !held[size_t(c[1])]; };
        int rows = n;
        std::vector<double> mean(size_t(n + 1), 0);
        int count = 0;
        for (const auto& c : cols) {
            if (!free(c)) continue;
            ++count;
            double l = 0;
            for (int r = 1; r <= n; ++r) {
                l += was[size_t(c[size_t(r)])].DistanceTo(was[size_t(c[size_t(r - 1)])]);
                mean[size_t(r)] += l;
                if (held[size_t(c[size_t(r)])]) rows = std::min(rows, r - 1);
            }
        }
        if (!count) continue;
        for (int r = 1; r <= n; ++r)
            if (mean[size_t(r)] / count >= seam.width) {
                rows = std::min(rows, std::max(2, r));
                break;
            }
        if (rows < 2) continue;
        for (const auto& c : cols) {
            if (!free(c)) continue;
            auto at = [&](int r) { return was[size_t(c[size_t(r)])]; };
            std::vector<double> l{0};
            for (int r = 1; r <= rows; ++r) l.push_back(l.back() + at(r).DistanceTo(at(r - 1)));
            const double L = l.back();
            if (!(L > 0)) continue;
            size_t j = 0;  // the curve's place nearest the column's start
            double best = 1e300;
            for (size_t i = 0; i < seam.curve.size(); ++i)
                if (const double d = seam.curve[i].DistanceTo(at(0)); d < best) best = d, j = i;
            ON_3dVector end = rows < n ? at(rows + 1) - at(rows - 1) : at(rows) - at(rows - 1);
            end.Unitize();
            const ON_3dVector a = L * seam.across[j], b = L * end;
            for (int r = 1; r < rows; ++r) {
                const double t = l[size_t(r)] / L, t2 = t * t, t3 = t2 * t;
                x[size_t(c[size_t(r)])] = (2 * t3 - 3 * t2 + 1) * at(0) + (t3 - 2 * t2 + t) * a + (3 * t2 - 2 * t3) * at(rows) + (t3 - t2) * b;
            }
        }
    }
}

// A part nothing holds stays as drawn. `part`: which each point is of.
void holdLoose(const Grid& g, const std::vector<int>& part, std::vector<char>& held, std::vector<ON_3dPoint>& x)
{
    std::vector<char> has(g.rest.size(), 0);
    for (size_t i = 0; i < held.size(); ++i)
        if (held[i]) has[size_t(part[i])] = 1;
    for (size_t i = 0; i < held.size(); ++i)
        if (!has[size_t(part[i])]) held[i] = 1, x[i] = g.rest[i];
}
std::vector<int> partsOf(const Grid& g)
{
    std::vector<int> part(g.rest.size());
    std::iota(part.begin(), part.end(), 0);
    for (const auto& q : cells(g))
        for (int k = 1; k < 4; ++k) part[size_t(rootOf(part, q[size_t(k)]))] = rootOf(part, q[0]);
    for (size_t i = 0; i < part.size(); ++i) part[i] = rootOf(part, int(i));
    return part;
}

std::vector<ON_3dVector> normalsOf(const std::vector<ON_3dPoint>& x, const std::vector<std::array<int, 4>>& faces)
{
    std::vector<ON_3dVector> n(x.size(), ON_3dVector::ZeroVector);
    for (const auto& f : faces) {
        const ON_3dVector a = ON_CrossProduct(x[size_t(f[2])] - x[size_t(f[0])], x[size_t(f[3])] - x[size_t(f[1])]);
        for (int k = 0; k < 4; ++k)
            if (f[size_t(k)] != f[size_t((k + 1) % 4)]) n[size_t(f[size_t(k)])] += a;
    }
    for (auto& v : n) v.Unitize();
    return n;
}

// How far each point of a sheet goes, for a thickness of two, to either side (the user, 2026-12-26: at a tip the lower
// side came out through the upper). At most points it is the normal (normalsOf). At a point the sheet turns sharply
// round (a tip an anchor is drawn up to, a leaning one above all) the average of its faces can face away from one of
// them: moved along it the point of one side goes out through that face of the other. There the direction is the one
// that faces all its faces as well as can be (the least of its dots with their normals at the point as large as can
// be), and it is longer, up to twice, so that the wall is not thinner there than elsewhere. Between the two it goes
// over gradually (a tip being drawn up does not jump).
std::vector<ON_3dVector> thicknessNormalsOf(const std::vector<ON_3dPoint>& x, const std::vector<std::array<int, 4>>& faces)
{
    std::vector<ON_3dVector> n = normalsOf(x, faces);
    std::vector<std::vector<ON_3dVector>> at(x.size());  // each point's faces' normals there
    for (const auto& f : faces) {
        ON_3dVector whole = ON_CrossProduct(x[size_t(f[2])] - x[size_t(f[0])], x[size_t(f[3])] - x[size_t(f[1])]);
        if (!whole.Unitize()) continue;
        for (int k = 0; k < 4; ++k) {
            const int v = f[size_t(k)];
            if (v == f[size_t((k + 1) % 4)]) continue;  // (a triangle's last point, once)
            int next = f[size_t((k + 1) % 4)], prev = f[size_t((k + 3) % 4)];
            if (prev == v) prev = f[size_t((k + 2) % 4)];
            ON_3dVector c = ON_CrossProduct(x[size_t(next)] - x[size_t(v)], x[size_t(prev)] - x[size_t(v)]);
            if (!c.Unitize() || c * whole < 0) c = whole;  // (a corner turned in on itself: the face's)
            at[size_t(v)].push_back(c);
        }
    }
    const double kFull = 0.4, kNone = 0.7, kLongest = 2;
    for (size_t v = 0; v < x.size(); ++v) {
        const auto& c = at[v];
        if (c.size() < 2 || n[v].IsZero()) continue;
        auto least = [&](const ON_3dVector& d) {
            double m = 2;
            for (const auto& a : c) m = std::min(m, d * a);
            return m;
        };
        const double was = least(n[v]);
        if (was >= kNone) continue;
        // The best direction lies as near one, two or three of the normals as the others let it: each of those tried.
        ON_3dVector best = n[v];
        double bestLeast = was;
        auto tryOne = [&](ON_3dVector d) {
            if (!d.Unitize()) return;
            if (const double m = least(d); m > bestLeast + 1e-12) best = d, bestLeast = m;
        };
        for (size_t i = 0; i < c.size(); ++i) {
            tryOne(c[i]);
            for (size_t j = i + 1; j < c.size(); ++j) {
                tryOne(c[i] + c[j]);
                for (size_t k = j + 1; k < c.size(); ++k) {
                    // d with d * c[i] = d * c[j] = d * c[k]: across the plane through the three normals' ends.
                    const ON_3dVector d = ON_CrossProduct(c[j] - c[i], c[k] - c[i]);
                    tryOne(d), tryOne(-d);
                }
            }
        }
        if (bestLeast <= was) continue;
        const double w = std::clamp((kNone - was) / (kNone - kFull), 0.0, 1.0);
        ON_3dVector d = (1 - w) * n[v] + w * best;
        if (!d.Unitize()) continue;
        const double m = least(d);
        const double longer = m > 1 / kLongest ? 1 / m : kLongest;
        n[v] = (1 + w * (longer - 1)) * d;
    }
    return n;
}

// The open chain through the open edge a-b of a net, between corners (points of one face) or once round.
EdgeChain openChain(const std::vector<std::vector<int>>& net, size_t points, int a, int b)
{
    std::map<Key, int> uses;
    std::vector<int> faces(points, 0);
    auto sides = [&](const std::function<void(int, int)>& f) {
        for (const auto& F : net)
            for (size_t k = 0; k < F.size(); ++k)
                if (const int p = F[k], q = F[(k + 1) % F.size()]; p != q) f(p, q);
    };
    sides([&](int p, int q) { ++uses[MembraneModel::key(p, q)], ++faces[size_t(p)]; });
    std::map<int, std::vector<int>> next, prev;  // along open edges, the way their faces run
    sides([&](int p, int q) {
        if (uses[MembraneModel::key(p, q)] == 1) next[p].push_back(q), prev[q].push_back(p);
    });
    EdgeChain c;
    auto has = [&](int p, int q) { return std::count(next[p].begin(), next[p].end(), q) > 0; };
    if (!has(a, b)) std::swap(a, b);
    if (!has(a, b)) return c;
    auto corner = [&](int v) { return faces[size_t(v)] == 1 || next[v].size() != 1 || prev[v].size() != 1; };
    c.pts = {a, b};
    while (!corner(c.pts.back())) {
        const int n = next[c.pts.back()][0];
        if (n == a) {
            c.closed = true;
            return c;
        }
        c.pts.push_back(n);
    }
    while (!corner(c.pts.front())) c.pts.insert(c.pts.begin(), prev[c.pts.front()][0]);
    if (c.pts.size() > 2 && c.pts.front() == c.pts.back()) c.pts.pop_back(), c.closed = true;
    return c;
}

SubDNet netOfMesh(const ON_Mesh& mesh)
{
    SubDNet net;
    std::map<std::array<double, 3>, int> at;  // points at one place joined
    std::vector<int> to;
    for (int i = 0; i < mesh.VertexCount(); ++i) {
        const ON_3dPoint p = mesh.Vertex(i);
        const auto [it, fresh] = at.emplace(std::array<double, 3>{p.x, p.y, p.z}, int(net.pts.size()));
        if (fresh) net.pts.push_back(p);
        to.push_back(it->second);
    }
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        std::vector<int> l;
        for (int k = 0; k < (F.IsQuad() ? 4 : 3); ++k) l.push_back(to[size_t(F.vi[k])]);
        net.faces.push_back(l);
    }
    return net;
}

int pow2(int d)
{
    int n = 1;
    while (n < d && n < 32) n *= 2;
    return n;
}

}  // namespace

// ================================================================ the cage

MembraneModel membraneOf(const ON_Geometry& g, int cellsEach, std::string* why, size_t most)
{
    MembraneModel m;
    SubDNet net;
    if (const ON_SubD* s = ON_SubD::Cast(&g)) {
        net = subdNet(*s);
        m.smooth = true;
    } else if (const ON_Mesh* mesh = ON_Mesh::Cast(&g)) {
        net = netOfMesh(*mesh);
    } else {
        const ON_Surface* s = ON_Surface::Cast(&g);
        if (const ON_Brep* b = ON_Brep::Cast(&g); b && b->m_F.Count() == 1 && b->FaceIsSurface(0)) s = b->m_F[0].SurfaceOf();
        if (!s) {
            if (why) *why = tr("Start from a SubD, a mesh or one untrimmed surface.");
            return m;
        }
        // Evenly by length along each way, judged on its middle line.
        const int n = std::clamp(cellsEach, 1, 50);
        std::vector<double> par[2];
        for (int dir = 0; dir < 2; ++dir) {
            const ON_Interval D = s->Domain(dir);
            const double mid = s->Domain(1 - dir).Mid();
            std::vector<double> len{0};
            ON_3dPoint last;
            const int fine = 400;
            for (int i = 0; i <= fine; ++i) {
                const double t = D.ParameterAt(double(i) / fine);
                const ON_3dPoint p = dir == 0 ? s->PointAt(t, mid) : s->PointAt(mid, t);
                if (i) len.push_back(len.back() + p.DistanceTo(last));
                last = p;
            }
            for (int i = 0; i <= n; ++i) {
                const double want = len.back() * i / n;
                size_t k = size_t(std::lower_bound(len.begin(), len.end(), want) - len.begin());
                k = std::clamp(k, size_t(1), size_t(fine));
                const double d = len[k] - len[k - 1];
                par[dir].push_back(i == 0 ? D.Min() : i == n ? D.Max() : D.ParameterAt((double(k - 1) + (d > 0 ? (want - len[k - 1]) / d : 0)) / fine));
            }
        }
        std::map<std::array<long long, 3>, int> at;
        const double tol = 1e-6 * std::max(s->BoundingBox().Diagonal().Length(), 1e-12);
        std::vector<int> id;
        for (double v : par[1])
            for (double u : par[0]) {
                const ON_3dPoint p = s->PointAt(u, v);
                const auto [it, fresh] = at.emplace(std::array<long long, 3>{std::llround(p.x / tol), std::llround(p.y / tol), std::llround(p.z / tol)}, int(net.pts.size()));
                if (fresh) net.pts.push_back(p);
                id.push_back(it->second);
            }
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                std::vector<int> l;
                for (int v : {id[size_t(j * (n + 1) + i)], id[size_t(j * (n + 1) + i + 1)], id[size_t((j + 1) * (n + 1) + i + 1)], id[size_t((j + 1) * (n + 1) + i)]})
                    if (l.empty() || (l.back() != v && l.front() != v)) l.push_back(v);
                if (l.size() > 2) net.faces.push_back(l);
            }
    }
    if (net.faces.empty()) {
        if (why) *why = tr("The object has no faces.");
        return {};
    }
    if (net.faces.size() > most) {
        if (why) *why = tr("That has %1 faces: start from a coarse one (QuadRemesh makes it coarser).", std::to_string(net.faces.size()));
        return {};
    }
    orientFaces(net);
    net.compact();
    m.points = net.pts;
    m.tips.insert(net.corners.begin(), net.corners.end());
    const bool quads = std::all_of(net.faces.begin(), net.faces.end(), [](const auto& f) { return f.size() == 4; });
    if (quads) {
        for (const auto& f : net.faces) m.faces.push_back({f[0], f[1], f[2], f[3]});
    } else {  // each face cut into four-sided ones round its middle
        std::map<Key, int> mids;
        auto middle = [&](int a, int b) {
            const auto [it, fresh] = mids.emplace(MembraneModel::key(a, b), int(m.points.size()));
            if (fresh) m.points.push_back((m.points[size_t(a)] + m.points[size_t(b)]) / 2);
            return it->second;
        };
        for (size_t f = 0; f < net.faces.size(); ++f) {
            const auto& F = net.faces[f];
            const int n = int(F.size());
            const int c = int(m.points.size());
            m.points.push_back(net.center(int(f)));
            for (int k = 0; k < n; ++k) m.faces.push_back({F[size_t(k)], middle(F[size_t(k)], F[size_t((k + 1) % n)]), c, middle(F[size_t((k + n - 1) % n)], F[size_t(k)])});
        }
    }
    return m;
}

// The user, 2026-12-26 (second report): a membrane edited with any SubD command and given to Membrane again kept its
// faces, but its grid was the net itself: twice as fine as the grid it was made on (SubD faces per grid cell 2 became
// 1), so in the tool it looked divided once more. Where the net still is the old grid's cells of two by two, the grid
// is found again.
//
// In such a net every point is of one of three kinds: a corner of the coarse cage (kept), the middle of a coarse edge,
// the middle of a coarse face. A face has one corner, one face middle across from it, and two edge middles. From one
// face's choice (which of its four points is the corner) the kinds follow over the whole piece, face by face: across a
// face, a corner faces a face middle and an edge middle an edge middle.
bool membraneCoarser(MembraneModel& m)
{
    enum : char { None = -1, Corner = 0, EdgeMid = 1, FaceMid = 2 };
    const size_t np = m.points.size(), nf = m.faces.size();
    if (!nf || !m.anchors.empty() || !m.fixedEdges.empty() || !m.holes.empty() || !m.cuts.empty() || !m.seams.empty()) return false;
    for (const auto& f : m.faces) {
        if (f[3] == f[2]) return false;  // a three-sided face
        for (int v : f)
            if (v < 0 || size_t(v) >= np) return false;
    }
    std::map<Key, std::vector<int>> facesOfEdge;
    std::vector<std::vector<int>> facesOf(np), next(np);
    for (size_t f = 0; f < nf; ++f)
        for (int k = 0; k < 4; ++k) {
            const int a = m.faces[f][size_t(k)], b = m.faces[f][size_t((k + 1) % 4)];
            if (a == b) return false;
            auto& fs = facesOfEdge[MembraneModel::key(a, b)];
            if (fs.empty()) next[size_t(a)].push_back(b), next[size_t(b)].push_back(a);
            fs.push_back(int(f));
            if (fs.size() > 2) return false;
            facesOf[size_t(a)].push_back(int(f));
        }
    auto across = [](char k) { return k == Corner ? char(FaceMid) : k == FaceMid ? char(Corner) : char(EdgeMid); };
    std::vector<char> kind(np, None), tried(np, None);
    std::vector<char> seen(nf, 0);
    for (size_t first = 0; first < nf; ++first) {
        if (seen[first]) continue;
        // The piece this face is of.
        std::vector<int> piece{int(first)};
        seen[first] = 1;
        for (size_t i = 0; i < piece.size(); ++i)
            for (int k = 0; k < 4; ++k) {
                const auto& F = m.faces[size_t(piece[i])];
                for (int g : facesOfEdge[MembraneModel::key(F[size_t(k)], F[size_t((k + 1) % 4)])])
                    if (!seen[size_t(g)]) seen[size_t(g)] = 1, piece.push_back(g);
            }
        std::vector<int> points;
        for (int f : piece)
            for (int v : m.faces[size_t(f)]) points.push_back(v);
        std::sort(points.begin(), points.end());
        points.erase(std::unique(points.begin(), points.end()), points.end());
        int best = -1, bestScore = -1;
        for (int start = 0; start < 4; ++start) {
            for (int v : points) tried[size_t(v)] = None;
            bool ok = true;
            auto put = [&](int v, char k) {
                if (tried[size_t(v)] == None) tried[size_t(v)] = k;
                else if (tried[size_t(v)] != k) ok = false;
            };
            const auto& F0 = m.faces[first];
            put(F0[size_t(start)], Corner), put(F0[size_t((start + 2) % 4)], FaceMid), put(F0[size_t((start + 1) % 4)], EdgeMid), put(F0[size_t((start + 3) % 4)], EdgeMid);
            // In the order the piece was gathered every face but the first shares an edge with one before it.
            std::vector<char> done(piece.size(), 0);
            done[0] = 1;
            for (bool more = true; more && ok;) {
                more = false;
                for (size_t i = 1; i < piece.size() && ok; ++i) {
                    if (done[i]) continue;
                    const auto& F = m.faces[size_t(piece[i])];
                    for (int k = 0; k < 4 && !done[i]; ++k) {
                        const int a = F[size_t(k)], b = F[size_t((k + 1) % 4)];
                        if (tried[size_t(a)] == None || tried[size_t(b)] == None) continue;
                        if ((tried[size_t(a)] == EdgeMid) == (tried[size_t(b)] == EdgeMid)) {
                            ok = false;
                            break;
                        }
                        put(F[size_t((k + 2) % 4)], across(tried[size_t(a)])), put(F[size_t((k + 3) % 4)], across(tried[size_t(b)]));
                        done[i] = 1, more = true;
                    }
                }
            }
            for (size_t i = 0; i < piece.size() && ok; ++i) ok = done[i] != 0;
            int score = 0;
            for (size_t i = 0; i < points.size() && ok; ++i) {
                const size_t v = size_t(points[i]);
                const size_t faces = facesOf[v].size(), edges = next[v].size();
                size_t corners = 0;
                for (int w : next[v]) corners += tried[size_t(w)] == Corner;
                if (tried[v] == FaceMid) ok = faces == 4 && edges == 4 && corners == 0;
                else if (tried[v] == EdgeMid) ok = ((faces == 4 && edges == 4) || (faces == 2 && edges == 3)) && corners == 2;
                else if (tried[v] == Corner) score += (m.tips.count(int(v)) ? 2 : 0) + (i == 0 ? 1 : 0);
                else ok = false;
            }
            if (ok && score > bestScore) best = start, bestScore = score;
            if (ok && start == best)
                for (int v : points) kind[size_t(v)] = tried[size_t(v)];
        }
        if (best < 0) return false;
    }
    // The coarse cage: the corners, and round each face middle its four faces' corners in turn.
    std::vector<int> to(np, -1);
    std::vector<ON_3dPoint> points;
    for (size_t v = 0; v < np; ++v)
        if (kind[v] == Corner) to[v] = int(points.size()), points.push_back(m.points[v]);
    std::vector<std::array<int, 4>> faces;
    for (size_t v = 0; v < np; ++v) {
        if (kind[v] != FaceMid) continue;
        struct Quarter {
            int corner, before, after;  // the face runs corner, before, v, after
        };
        std::vector<Quarter> q;
        for (int f : facesOf[v]) {
            const auto& F = m.faces[size_t(f)];
            const int k = int(std::find(F.begin(), F.end(), int(v)) - F.begin());
            q.push_back({F[size_t((k + 2) % 4)], F[size_t((k + 3) % 4)], F[size_t((k + 1) % 4)]});
        }
        std::array<int, 4> c{};
        size_t at = 0;
        for (int i = 0; i < 4; ++i) {
            c[size_t(i)] = to[size_t(q[at].corner)];
            const auto it = std::find_if(q.begin(), q.end(), [&](const Quarter& x) { return x.after == q[at].before; });
            if (it == q.end()) return false;  // the faces round it do not all run the same way
            at = size_t(it - q.begin());
        }
        if (at != 0 || std::set<int>(c.begin(), c.end()).size() != 4) return false;
        faces.push_back(c);
    }
    if (faces.empty()) return false;
    // Where the net has the points the cage will not have (MembraneModel::shape): each against the middle of the cage's
    // points round it, which is where the cage's first division puts it.
    std::vector<std::pair<ON_3dPoint, ON_3dPoint>> shape;
    for (size_t v = 0; v < np; ++v) {
        if (kind[v] != EdgeMid && kind[v] != FaceMid) continue;
        ON_3dPoint s = ON_3dPoint::Origin;
        int k = 0;
        if (kind[v] == EdgeMid) {
            for (int w : next[v])
                if (kind[size_t(w)] == Corner) s += m.points[size_t(w)], ++k;
        } else {
            for (int f : facesOf[v]) {
                const auto& F = m.faces[size_t(f)];
                const int at = int(std::find(F.begin(), F.end(), int(v)) - F.begin());
                s += m.points[size_t(F[size_t((at + 2) % 4)])], ++k;
            }
        }
        if (k == (kind[v] == EdgeMid ? 2 : 4)) shape.push_back({s / k, m.points[v]});
    }
    m.shape.insert(m.shape.begin(), std::move(shape));  // (found coarser once more: this one's division comes before)
    std::set<int> tips;
    for (int v : m.tips)
        if (v >= 0 && size_t(v) < np && to[size_t(v)] >= 0) tips.insert(to[size_t(v)]);
    m.points = std::move(points), m.faces = std::move(faces), m.tips = std::move(tips);
    return true;
}

// What holds each part of the cage to begin with. A sheet: its corners. Any other shape by its sharp edges and its rims:
// where they turn a corner, an anchor; one that runs round gently (a tube's rim, a capped cylinder's) is held all along. A
// shape with too little of that gets its far ends too, so that it does not close up on itself.
void anchorCorners(MembraneModel& m)
{
    const size_t np = m.points.size();
    std::vector<int> count(np, 0), face(np, -1), corner(np, 0), part(np);
    std::iota(part.begin(), part.end(), 0);
    std::map<Key, std::vector<int>> edges;
    std::vector<ON_3dVector> normal;
    for (size_t f = 0; f < m.faces.size(); ++f) {
        const auto& F = m.faces[f];
        for (size_t k = 0; k < 4; ++k) {
            const int v = F[k], w = F[(k + 1) % 4];
            if (v == w) continue;
            ++count[size_t(v)], face[size_t(v)] = int(f), corner[size_t(v)] = int(k);
            edges[MembraneModel::key(v, w)].push_back(int(f));
            part[size_t(rootOf(part, v))] = rootOf(part, w);
        }
        ON_3dVector n = ON_CrossProduct(m.points[size_t(F[2])] - m.points[size_t(F[0])], m.points[size_t(F[3])] - m.points[size_t(F[1])]);
        n.Unitize();
        normal.push_back(n);
    }
    auto add = [&](int v) {
        const int k = corner[size_t(v)];
        m.anchors.push_back({face[size_t(v)], double(k == 1 || k == 2), double(k >= 2), m.points[size_t(v)]});
    };
    std::map<int, std::vector<int>> parts;
    for (size_t v = 0; v < np; ++v)
        if (count[v]) parts[rootOf(part, int(v))].push_back(int(v));
    // Which way out is for each part: whether its faces as they run look away from its middle.
    std::map<int, double> out;
    auto middle = [&](int f) {
        const auto& F = m.faces[size_t(f)];
        return (m.points[size_t(F[0])] + m.points[size_t(F[1])] + m.points[size_t(F[2])] + m.points[size_t(F[3])]) / 4;
    };
    {
        std::map<int, ON_3dPoint> centre;
        for (const auto& [root, pts] : parts) {
            ON_3dPoint c = ON_3dPoint::Origin;
            for (int v : pts) c += m.points[size_t(v)];
            centre[root] = c / double(pts.size());
        }
        for (size_t f = 0; f < m.faces.size(); ++f) {
            const auto& F = m.faces[f];
            const int root = rootOf(part, F[0]);
            out[root] += (middle(int(f)) - centre[root]) * ON_CrossProduct(m.points[size_t(F[2])] - m.points[size_t(F[0])], m.points[size_t(F[3])] - m.points[size_t(F[1])]);
        }
    }
    std::map<int, std::vector<int>> sharp;  // at each point: the other ends of its sharp edges and its rims
    std::set<int> inward;                   // points on edges that turn inwards
    std::map<int, std::vector<int>> rim;  // at each point of a rim: its neighbours along it
    for (const auto& [e, f] : edges) {
        if (f.size() == 1) {
            rim[e.first].push_back(e.second), rim[e.second].push_back(e.first);
            continue;
        }
        if (f.size() == 2) {
            // (The two faces may run opposite ways round: the same shape either way.)
            const double c = normal[size_t(f[0])] * normal[size_t(f[1])];
            if (c > std::cos(55 * ON_PI / 180)) continue;
            // One that turns inwards (where a bridge or a branch leaves a wall) holds nothing: an anchor there pulled a
            // small spike into the cloth (the user, 2026-12-14).
            const double side = (middle(f[1]) - middle(f[0])) * normal[size_t(f[0])];
            if (side * out[rootOf(part, e.first)] > 0) {
                inward.insert(e.first), inward.insert(e.second);
                continue;
            }
        }
        sharp[e.first].push_back(e.second), sharp[e.second].push_back(e.first);
    }
    auto gentle = [&](int v) {  // the edges there run on through it
        const auto it = sharp.find(v);
        if (it == sharp.end() || it->second.size() != 2) return false;
        ON_3dVector a = m.points[size_t(v)] - m.points[size_t(it->second[0])], b = m.points[size_t(it->second[1])] - m.points[size_t(v)];
        return a.Unitize() && b.Unitize() && a * b > std::cos(55 * ON_PI / 180);
    };
    // How far a rim turns at a point, in degrees; below 0 where it turns into the cloth (the hollow between two tips).
    std::vector<ON_3dPoint> in(np, ON_3dPoint::Origin);
    for (size_t f = 0; f < m.faces.size(); ++f)
        for (size_t k = 0; k < 4; ++k)
            if (m.faces[f][k] != m.faces[f][(k + 1) % 4]) in[size_t(m.faces[f][k])] += middle(int(f));
    auto turn = [&](int v) {
        const auto& n = rim[v];
        if (n.size() != 2) return 180.0;
        ON_3dVector a = m.points[size_t(v)] - m.points[size_t(n[0])], b = m.points[size_t(n[1])] - m.points[size_t(v)], d = b - a,
                    c = in[size_t(v)] / count[size_t(v)] - m.points[size_t(v)];
        if (!a.Unitize() || !b.Unitize()) return 0.0;
        d = b - a;
        const double deg = std::acos(std::clamp(a * b, -1.0, 1.0)) * 180 / ON_PI;
        return d.Unitize() && c.Unitize() && d * c < -0.3 ? -deg : deg;
    };
    for (const auto& [root, pts] : parts) {
        std::vector<int> given;  // what holds it so far
        std::set<int> seen;
        std::vector<std::vector<int>> rings;
        // Each rim on its own. One with ends (points of one face only) or tips made so: those. Otherwise one that turns
        // sharply: its corners, not the hollows between them; a round one: held all along, however coarse its net is.
        bool sheet = false;
        std::set<int> done;
        for (int first : pts) {
            if (!rim.count(first) || done.count(first)) continue;
            std::vector<int> loop, open{first};
            bool once = true;
            done.insert(first);
            while (!open.empty()) {  // in order round it
                const int v = open.back();
                open.pop_back();
                loop.push_back(v);
                once = once && rim[v].size() == 2;
                for (int w : rim[v])
                    if (done.insert(w).second) {
                        open.push_back(w);
                        if (once) break;  // one way round
                    }
            }
            std::vector<int> ends;
            for (int v : loop)
                if (count[size_t(v)] == 1 || m.tips.count(v)) ends.push_back(v), sheet = sheet || count[size_t(v)] == 1;
            if (ends.empty()) {
                double most = 0;
                for (int v : loop) most = std::max(most, turn(v));
                if (most >= 75 || !once || loop.size() < 5) {
                    for (int v : loop)
                        if (turn(v) >= std::max(55.0, 0.7 * most) && !inward.count(v)) ends.push_back(v);
                } else {
                    for (size_t i = 0; i < loop.size(); ++i) m.fixedEdges[MembraneModel::key(loop[i], loop[(i + 1) % loop.size()])] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
                    given.insert(given.end(), loop.begin(), loop.end());
                    rings.push_back(loop);
                }
            }
            for (int v : ends) add(v), given.push_back(v);
        }
        for (int v : pts)
            if (m.tips.count(v) && !rim.count(v)) add(v), given.push_back(v), seen.insert(v);
        if (sheet) continue;
        for (int v : pts) {
            const auto it = sharp.find(v);
            if (it == sharp.end() || seen.count(v)) continue;
            if (!gentle(v)) {
                if (it->second.size() > 1 && !inward.count(v)) add(v), given.push_back(v);
                continue;
            }
            std::vector<int> ring{v};  // once round?
            for (int from = it->second[0], at = v; gentle(at);) {
                const auto& s = sharp[at];
                const int next = s[0] == from ? s[1] : s[0];
                from = at, at = next;
                if (at == v) break;
                ring.push_back(at);
            }
            if (!gentle(ring.back())) continue;
            for (size_t i = 0; i < ring.size(); ++i) {
                seen.insert(ring[i]), given.push_back(ring[i]);
                m.fixedEdges[MembraneModel::key(ring[i], ring[(i + 1) % ring.size()])] = {ON_3dVector::ZeroVector, ON_3dVector::ZeroVector};
            }
            rings.push_back(std::move(ring));
        }
        ON_BoundingBox box;
        for (int v : pts) box.Set(m.points[size_t(v)], true);
        const double size = box.Diagonal().Length();
        if (rings.size() + given.size() == 0) {  // smooth all over: the ends of its box, all that reach as far
            std::set<int> ends;
            for (int axis = 0; axis < 3; ++axis)
                for (int way : {-1, 1}) {
                    double far = -1e300;
                    for (int v : pts) far = std::max(far, way * m.points[size_t(v)][axis]);
                    std::vector<int> as;
                    for (int v : pts)
                        if (way * m.points[size_t(v)][axis] > far - 1e-6 * size) as.push_back(v);
                    const size_t step = (as.size() + 7) / 8;
                    for (size_t i = 0; i < as.size(); i += step) ends.insert(as[i]);
                }
            for (int v : ends) add(v);
            continue;
        }
        if (rings.size() != 1 || given.size() != rings[0].size()) continue;
        // One ring only (a bowl, a dome): its far end too.
        ON_3dPoint c = ON_3dPoint::Origin;
        for (int v : rings[0]) c += m.points[size_t(v)];
        c = c / double(rings[0].size());
        ON_3dVector n = ON_3dVector::ZeroVector;
        for (size_t i = 0; i < rings[0].size(); ++i) n += ON_CrossProduct(m.points[size_t(rings[0][i])] - c, m.points[size_t(rings[0][(i + 1) % rings[0].size()])] - c);
        if (!n.Unitize()) continue;
        int top = -1;
        double far = 0.05 * size;
        for (int v : pts) {
            const ON_3dVector d = m.points[size_t(v)] - c;
            const double h = std::abs(d * n), off = (d - (d * n) * n).Length();
            if (h - 1e-3 * off > far) far = h - 1e-3 * off, top = v;
        }
        if (top >= 0) add(top);
    }
}

// The anchors at cage points: point -> its anchor.
static std::map<int, size_t> anchoredPoints(const MembraneModel& m)
{
    std::map<int, size_t> at;
    for (size_t i = 0; i < m.anchors.size(); ++i) {
        const MembraneAnchor& a = m.anchors[i];
        const bool u = a.u > 1 - 1e-6, v = a.v > 1 - 1e-6;
        if ((!u && a.u > 1e-6) || (!v && a.v > 1e-6) || a.face < 0 || size_t(a.face) >= m.faces.size()) continue;
        at[m.faces[size_t(a.face)][size_t(v ? (u ? 2 : 3) : (u ? 1 : 0))]] = i;
    }
    return at;
}

std::set<std::pair<int, int>> membraneRings(const MembraneModel& m)
{
    MembraneModel fresh;
    fresh.points = m.points, fresh.faces = m.faces, fresh.smooth = m.smooth, fresh.tips = m.tips;
    anchorCorners(fresh);
    const auto at = anchoredPoints(m);
    std::vector<int> of(m.points.size());
    std::iota(of.begin(), of.end(), 0);
    for (const auto& [e, d] : fresh.fixedEdges) of[size_t(rootOf(of, e.first))] = rootOf(of, e.second);
    std::map<int, std::set<int>> rings;
    std::set<int> part;  // one with some of its edges held along
    for (const auto& [e, d] : fresh.fixedEdges) {
        auto& r = rings[rootOf(of, e.first)];
        r.insert(e.first), r.insert(e.second);
        if (m.fixedEdges.count(e)) part.insert(rootOf(of, e.first));
    }
    // A rim held at a few of its points only (between the tips of a membrane made before it hangs in shallow hollows, and
    // looks round) is no ring: it keeps its tips.
    std::set<std::pair<int, int>> out;
    for (const auto& [e, d] : fresh.fixedEdges) {
        const int root = rootOf(of, e.first);
        const auto& r = rings[root];
        const size_t n = size_t(std::count_if(r.begin(), r.end(), [&](int v) { return at.count(v) > 0; }));
        if (part.count(root) || n == 0 || 4 * n >= 3 * r.size()) out.insert(e);
    }
    return out;
}

bool holdRings(MembraneModel& m, bool along)
{
    const auto edges = membraneRings(m);
    if (edges.empty()) return false;
    auto at = anchoredPoints(m);
    std::set<int> ring;
    for (const auto& e : edges) ring.insert(e.first), ring.insert(e.second);
    if (along) {
        std::set<size_t> out;
        for (int v : ring)
            if (const auto it = at.find(v); it != at.end() && m.anchors[it->second].at.DistanceTo(m.points[size_t(v)]) < 1e-9 * (1 + m.points[size_t(v)].MaximumCoordinate())) out.insert(it->second);
        std::vector<MembraneAnchor> kept;
        for (size_t i = 0; i < m.anchors.size(); ++i)
            if (!out.count(i)) kept.push_back(m.anchors[i]);
        m.anchors = std::move(kept);
        for (const auto& e : edges) m.fixedEdges.emplace(e, std::make_pair(ON_3dVector::ZeroVector, ON_3dVector::ZeroVector));
        return true;
    }
    for (const auto& e : edges) {
        const auto held = m.fixedEdges.find(e);
        for (const auto& [v, move] : {std::pair{e.first, held == m.fixedEdges.end() ? ON_3dVector::ZeroVector : held->second.first}, {e.second, held == m.fixedEdges.end() ? ON_3dVector::ZeroVector : held->second.second}}) {
            if (at.count(v)) continue;
            for (size_t f = 0; f < m.faces.size() && !at.count(v); ++f)
                for (size_t k = 0; k < 4; ++k)
                    if (m.faces[f][k] == v) {
                        at[v] = m.anchors.size();
                        m.anchors.push_back({int(f), double(k == 1 || k == 2), double(k >= 2), m.points[size_t(v)] + move});
                        break;
                    }
        }
    }
    for (const auto& e : edges) m.fixedEdges.erase(e);
    return true;
}

MembraneAnchor membranePlace(const MembraneModel& m, const ON_3dPoint& near, const ON_3dPoint& at)
{
    MembraneAnchor out{-1, 0, 0, at};
    const ON_3dPoint& p = near;
    double best = 1e300;
    for (size_t f = 0; f < m.faces.size(); ++f) {
        ON_3dPoint P[4];
        for (size_t k = 0; k < 4; ++k) P[k] = m.points[size_t(m.faces[f][k])];
        auto point = [&](double u, double v) { return (1 - u) * (1 - v) * P[0] + u * (1 - v) * P[1] + u * v * P[2] + (1 - u) * v * P[3]; };
        // The nearest of a few places, then closer and closer about it.
        double u = 0.5, v = 0.5, d = 1e300;
        for (double step = 0.25; step > 1e-5; step /= 2) {
            for (bool moved = true; moved;) {
                moved = false;
                const double u0 = u, v0 = v;
                for (int i = -1; i <= 1; ++i)
                    for (int j = -1; j <= 1; ++j) {
                        const double a = std::clamp(u0 + i * step, 0.0, 1.0), b = std::clamp(v0 + j * step, 0.0, 1.0), q = point(a, b).DistanceTo(p);
                        if (q < d * (1 - 1e-12)) moved = moved || i || j, d = q, u = a, v = b;
                    }
            }
        }
        if (d < best * (1 - 1e-9)) best = d, out.face = int(f), out.u = u, out.v = v;
    }
    const double snap = 0.5 / std::max(1, m.s.density);
    for (double* c : {&out.u, &out.v}) *c = *c < snap ? 0 : *c > 1 - snap ? 1 : *c;
    return out;
}

// ================================================================ relaxed

namespace {

// What depends on the cage alone, not on the anchors and settings: the divided nets with their springs, coarse to fine,
// and the result's faces and rim. Kept from one time to the next, as an anchor is dragged.
struct Prepared {
    std::vector<ON_3dPoint> points;
    std::vector<std::array<int, 4>> faces;
    std::set<Key> cuts, creases;
    std::map<int, double> holes;
    bool smooth = false, joinHoles = true, keepShape = false;
    std::vector<std::vector<std::pair<ON_3dPoint, ON_3dPoint>>> shape;
    std::set<int> pin;  // keepShape, smooth: the cage's points an anchor is at (they stay where they are as it is divided)
    int density = 0;
    Opened o;
    std::vector<Grid> grids;
    std::vector<Cloth> cloths;
    std::vector<std::vector<int>> parts;
    MembraneShape out;  // faces, cageFace, uv, rim, rimCage, rimFace
};

// The faces and the rim of a divided net.
void facesOf(const Opened& o, const Grid& g, const std::vector<std::pair<int, int>>& rim, MembraneShape& out)
{
    for (size_t p = 0; p < g.at.size(); ++p)
        for (int j = 0; j < g.n; ++j)
            for (int i = 0; i < g.n; ++i) {
                const int a = g.id(p, i, j), b = g.id(p, i + 1, j), c = g.id(p, i + 1, j + 1), d = g.id(p, i, j + 1);
                std::vector<int> q;
                std::vector<std::array<double, 2>> uv;
                const std::array<std::pair<int, std::array<double, 2>>, 4> at{{{a, uvAt(o.pieces[p], double(i) / g.n, double(j) / g.n)},
                                                                               {b, uvAt(o.pieces[p], double(i + 1) / g.n, double(j) / g.n)},
                                                                               {c, uvAt(o.pieces[p], double(i + 1) / g.n, double(j + 1) / g.n)},
                                                                               {d, uvAt(o.pieces[p], double(i) / g.n, double(j + 1) / g.n)}}};
                for (const auto& [v, w] : at)
                    if (q.empty() || (q.back() != v && q.front() != v)) q.push_back(v), uv.push_back(w);
                if (q.size() < 3) continue;
                out.faces.push_back({q[0], q[1], q[2], q.size() > 3 ? q[3] : q[2]});
                out.cageFace.push_back(o.pieces[p].face);
                out.uv.push_back({uv[0], uv[1], uv[2], uv.size() > 3 ? uv[3] : uv[2]});
            }
    std::unordered_map<std::uint64_t, std::pair<Key, int>> cage;
    for (size_t p = 0; p < g.at.size(); ++p)
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i < g.n; ++i) cage[pack(sideNode(g, p, k, i, 0), sideNode(g, p, k, i + 1, 0))] = {o.pieces[p].side[size_t(k)], o.pieces[p].face};
    out.rim = rim;
    for (const auto& [a, b] : out.rim) {
        const auto it = cage.find(pack(a, b));
        out.rimCage.push_back(it == cage.end() ? kNone : it->second.first);
        out.rimFace.push_back(it == cage.end() ? -1 : it->second.second);
    }
}

// MembraneModel::shape: the points a division added are put where the edited net has them (a point is found by where
// the division put it, to a millionth of the cage's size).
void placeAsEdited(Grid& fine, size_t old, const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& shape)
{
    ON_BoundingBox box;
    for (const auto& p : fine.rest) box.Set(p, true);
    const double cell = std::max(1e-12, 1e-6 * box.Diagonal().Length());
    auto key = [&](double x, double y, double z) {
        return std::array<long long, 3>{std::llround(x / cell), std::llround(y / cell), std::llround(z / cell)};
    };
    std::map<std::array<long long, 3>, std::vector<size_t>> at;
    for (size_t k = 0; k < shape.size(); ++k) at[key(shape[k].first.x, shape[k].first.y, shape[k].first.z)].push_back(k);
    for (size_t i = old; i < fine.rest.size(); ++i) {
        const ON_3dPoint p = fine.rest[i];
        const auto c = key(p.x, p.y, p.z);
        double best = cell;
        int found = -1;
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = at.find({c[0] + dx, c[1] + dy, c[2] + dz});
                    if (it == at.end()) continue;
                    for (size_t k : it->second)
                        if (const double d = shape[k].first.DistanceTo(p); d < best) best = d, found = int(k);
                }
        if (found >= 0) fine.rest[i] = fine.x[i] = shape[size_t(found)].second;
    }
}

std::shared_ptr<const Prepared> prepared(const MembraneModel& m)
{
    const int density = pow2(m.s.density);
    static thread_local std::shared_ptr<const Prepared> last;
    std::set<Key> creases;
    if (m.smooth)
        for (const auto& [e, d] : m.fixedEdges) creases.insert(e);
    // An edited membrane's anchors hold the net's own points: where the net is divided on smoothly, those stay (the
    // cloth comes to a point there, as the SubD it was does at a point held sharp), so that nothing is drawn aside.
    std::set<int> pin;
    if (m.keepShape && m.smooth)
        for (const MembraneAnchor& a : m.anchors) {
            if (a.face < 0 || a.face >= int(m.faces.size())) continue;
            const bool u0 = a.u < 1e-6, u1 = a.u > 1 - 1e-6, v0 = a.v < 1e-6, v1 = a.v > 1 - 1e-6;
            if ((u0 || u1) && (v0 || v1)) pin.insert(m.faces[size_t(a.face)][size_t(v0 ? (u0 ? 0 : 1) : (u0 ? 3 : 2))]);
        }
    if (last && last->density == density && last->smooth == m.smooth && last->points == m.points && last->faces == m.faces && last->cuts == m.cuts && last->creases == creases && last->holes == m.holes && last->joinHoles == m.joinHoles && last->keepShape == m.keepShape && last->shape == m.shape && last->pin == pin) return last;
    auto made = std::make_shared<Prepared>();
    Prepared& p0 = *made;
    p0.points = m.points, p0.faces = m.faces, p0.cuts = m.cuts, p0.creases = creases, p0.holes = m.holes, p0.joinHoles = m.joinHoles, p0.smooth = m.smooth, p0.density = density, p0.keepShape = m.keepShape, p0.shape = m.shape, p0.pin = pin;
    p0.o = open(m);
    const Opened& o = p0.o;
    if (!o.pieces.empty()) {
        p0.grids.push_back(first(o));
        // keepShape: down to the net that was given its points are where that net has them (nothing rounded off as a
        // SubD's division would); from there on a SubD's is divided as a SubD is, the points of `pin` staying.
        while (p0.grids.back().n < density) {
            const size_t old = p0.grids.back().rest.size();
            const size_t division = p0.grids.size() - 1;
            const bool asGiven = m.keepShape && division < m.shape.size();
            p0.grids.push_back(divided(p0.grids.back(), o, m.smooth && !asGiven));
            Grid& fine = p0.grids.back();
            if (asGiven) {
                placeAsEdited(fine, old, m.shape[division]);
            } else if (m.smooth) {
                const Grid& coarse = p0.grids[p0.grids.size() - 2];
                for (int v : pin)
                    if (v >= 0 && size_t(v) < old) fine.rest[size_t(v)] = coarse.rest[size_t(v)];
            }
        }
        for (const Grid& g : p0.grids) p0.cloths.push_back(clothOf(g)), p0.parts.push_back(partsOf(g));
        facesOf(o, p0.grids.back(), p0.cloths.back().rim, p0.out);
    }
    return last = made;
}

}  // namespace

std::vector<ON_3dVector> thicknessNormals(const std::vector<ON_3dPoint>& x, const std::vector<std::array<int, 4>>& faces)
{
    return thicknessNormalsOf(x, faces);
}

MembraneShape relaxMembrane(const MembraneModel& m, const MembraneShape* from, bool quick)
{
    MembraneShape out;
    if (m.empty()) return out;
    const auto net = prepared(m);
    if (net->grids.empty()) return out;
    out = net->out;
    const bool warm = from && from->x.size() == net->grids.back().rest.size();
    std::vector<ON_3dPoint> x;
    std::vector<char> held;
    for (size_t level = warm ? net->grids.size() - 1 : 0; level < net->grids.size(); ++level) {
        const Grid& g = net->grids[level];
        const bool last = level + 1 == net->grids.size();
        if (warm) {
            x = from->x;
        } else if (level == 0) {
            x = g.rest;
        } else {  // the coarser one's, with the points between
            const Grid& coarse = net->grids[level - 1];
            const size_t old = x.size();
            for (size_t i = 0; i < g.from.size(); ++i) {
                const auto& f = g.from[i];
                ON_3dPoint s = ON_3dPoint::Origin;
                ON_3dVector own = ON_3dVector::ZeroVector;
                int k = 0;
                for (; k < 4 && f[size_t(k)] >= 0; ++k) s += x[size_t(f[size_t(k)])], own += ON_3dVector(coarse.rest[size_t(f[size_t(k)])]);
                ON_3dPoint p = s / std::max(1, k);
                // keepShape: as far from the middle of the points round it as the shape that was given has it.
                if (m.keepShape && k > 0 && old + i < g.rest.size()) p += ON_3dVector(g.rest[old + i]) - own / k;
                x.push_back(p);
            }
            // keepShape: and the points there were go as this division moves them in the shape that was given (a SubD's
            // division draws its points in), so that, nothing pulling, the cloth is that shape at every fineness.
            if (m.keepShape)
                for (size_t v = 0; v < old && v < coarse.rest.size(); ++v) x[v] += g.rest[v] - coarse.rest[v];
        }
        hold(m, net->o, g, x, held, out);
        holdLoose(g, net->parts[level], held, x);
        const Cloth& cloth = net->cloths[level];
        if (level == 0 && !warm && !m.keepShape) {  // a first guess: as if it had no size of its own
            MembraneSettings all = m.s;
            all.elasticity = 100, all.neck = 0;
            balance(cloth, net->grids.data(), level + 1, all, held, x, 1, 0, nullptr);
        }
        balance(cloth, net->grids.data(), level + 1, m.s, held, x, quick ? 4 : last ? 60 : 30, (quick ? 1e-3 : last ? 5e-5 : 1e-3) * cloth.size, &out.steps);
    }
    bend(m, out, held, x);
    out.rest = net->grids.back().rest, out.x = std::move(x), out.held = std::move(held);
    if (m.keepShape && m.smooth) {  // (MembraneShape::lift)
        const Grid& given = net->grids[std::min(m.shape.size(), net->grids.size() - 1)];
        out.liftCells = given.n;
        out.lift.assign(out.x.size(), ON_3dVector::ZeroVector);
        for (size_t v = 0; v < given.rest.size() && v < out.lift.size(); ++v) out.lift[v] = given.rest[v] - out.rest[v];
        out.given = given.n == net->grids.back().n;
    }
    return out;
}

MembraneShape membraneResult(const MembraneModel& m, const MembraneShape& s, int density)
{
    const auto net = prepared(m);
    if (s.empty() || net->grids.empty() || s.x.size() != net->grids.back().rest.size()) return s;
    // A division keeps the points there were and adds its own after them: a coarser net is the first of the points. Every
    // place something is held at stays in it.
    size_t level = 0, need = 0;
    for (int a : s.anchorPoint) need = std::max(need, size_t(a + 1));
    while (level + 1 < net->grids.size() && (net->grids[level].n < density || net->grids[level].rest.size() < need)) ++level;
    if (level + 1 >= net->grids.size()) return s;
    MembraneShape out;
    if (!s.lift.empty() && net->grids[level].n == s.liftCells) {  // the net that was given: its points go with the cloth's
        out.lift.assign(s.lift.begin(), s.lift.begin() + std::ptrdiff_t(std::min(net->grids[level].rest.size(), s.lift.size())));
        out.given = true;
    }
    facesOf(net->o, net->grids[level], net->cloths[level].rim, out);
    const size_t n = net->grids[level].rest.size();
    auto head = [&](const auto& v) { return std::decay_t<decltype(v)>(v.begin(), v.begin() + std::ptrdiff_t(std::min(n, v.size()))); };
    out.rest = head(s.rest), out.x = head(s.x), out.held = head(s.held);
    out.anchorPoint = s.anchorPoint, out.steps = s.steps, out.coarser = true;
    for (const auto& seam : s.seamColumns) {
        out.seamColumns.emplace_back();
        for (const auto& col : seam) {
            std::vector<int> c;
            for (int v : col)
                if (size_t(v) < n) c.push_back(v);
            if (!col.empty() && size_t(col[0]) < n) out.seamColumns.back().push_back(std::move(c));
        }
    }
    return out;
}

// ================================================================ results

SubDNet membraneNet(const MembraneShape& s, std::vector<int>* to)
{
    SubDNet net;
    net.pts = s.x;
    const bool given = s.given && s.lift.size() == s.x.size();
    if (given)
        for (size_t v = 0; v < net.pts.size(); ++v) net.pts[v] += s.lift[v];
    for (const auto& f : s.faces) {
        net.faces.push_back({f[0], f[1], f[2]});
        if (f[3] != f[2]) net.faces.back().push_back(f[3]);
    }
    const size_t n = s.x.size();
    std::vector<std::vector<int>> rim(n), near(n), over(n);
    std::vector<char> quads(n, 1);
    for (const auto& [a, b] : s.rim) rim[size_t(a)].push_back(b), rim[size_t(b)].push_back(a);
    for (const auto& F : net.faces)
        for (size_t k = 0; k < F.size(); ++k) {
            near[size_t(F[k])].push_back(F[(k + 1) % F.size()]);  // each edge once inside: the next point of each face
            if (F.size() == 4) over[size_t(F[k])].push_back(F[(k + 2) % 4]);
            else quads[size_t(F[k])] = 0;
        }
    // A held rim point is a tip, unless the rim runs straight on held through it.
    std::vector<char> tip(n, 0);
    for (size_t v = 0; v < n; ++v) {
        if (!s.held[v] || rim[v].empty()) continue;
        tip[v] = 1;
        if (rim[v].size() == 2 && s.held[size_t(rim[v][0])] && s.held[size_t(rim[v][1])]) {
            ON_3dVector a = s.x[v] - s.x[size_t(rim[v][0])], b = s.x[size_t(rim[v][1])] - s.x[v];
            if (a.Unitize() && b.Unitize() && a * b > std::cos(35 * ON_PI / 180)) tip[v] = 0;
        }
        if (tip[v]) net.corners.insert(int(v));
    }
    // Inside a coarser net an anchor the cloth runs steeply up to is a point too (its first edges creased): a smooth one
    // would need its net point far beyond it.
    if (s.coarser)
        for (size_t v = 0; v < n; ++v) {
            if (!s.held[v] || !rim[v].empty() || near[v].size() < 3) continue;
            ON_3dVector sum = ON_3dVector::ZeroVector;
            bool alone = true;  // not on a line held along
            for (int w : near[v]) {
                ON_3dVector d = s.x[size_t(w)] - s.x[v];
                alone = alone && !s.held[size_t(w)];
                if (d.Unitize()) sum += d;
            }
            if (!alone || sum.Length() < 0.5 * double(near[v].size())) continue;
            tip[v] = 1;
            net.corners.insert(int(v));
            for (int w : near[v]) net.creases.insert(MembraneModel::key(int(v), w));
        }
    // The smooth surface runs inside its net: held points are moved out until it passes through where they are held.
    // (Not the others, in a coarser net either: that turned faces over under a deep hollow of a rim, and was no closer.)
    // (An edited membrane taken again: its net is the one that was given, the cloth already the surface inside it.)
    for (int round = 0; round < (given ? 0 : 12); ++round)
        for (size_t v = 0; v < n; ++v) {
            if (!s.held[v] || tip[v]) continue;
            if (rim[v].size() == 2) {
                net.pts[v] = 1.5 * s.x[v] - (net.pts[size_t(rim[v][0])] + net.pts[size_t(rim[v][1])]) / 4;
            } else if (rim[v].empty() && quads[v] && near[v].size() >= 3) {
                const double k = double(near[v].size());
                ON_3dPoint e = ON_3dPoint::Origin, f = ON_3dPoint::Origin;
                for (int w : near[v]) e += net.pts[size_t(w)];
                for (int w : over[v]) f += net.pts[size_t(w)];
                net.pts[v] = (k * (k + 5) * s.x[v] - 4 * e - f) / (k * k);
            }
        }
    auto map = net.compact();
    if (to) *to = std::move(map);
    return net;
}

ON_Mesh membraneMesh(const MembraneShape& s, double thickness)
{
    ON_Mesh m;
    const int n = int(s.x.size());
    const bool solid = thickness > 0;
    const auto normal = solid ? thicknessNormalsOf(s.x, s.faces) : normalsOf(s.x, s.faces);
    for (int side = 0; side < (solid ? 2 : 1); ++side) {
        const double h = solid ? (side ? -0.5 : 0.5) * thickness : 0;
        for (int i = 0; i < n; ++i) m.SetVertex(side * n + i, s.x[size_t(i)] + h * normal[size_t(i)]);
        for (const auto& f : s.faces) {
            const int o = side * n;
            if (side == 0) m.SetQuad(m.FaceCount(), f[0], f[1], f[2], f[3]);
            else if (f[2] == f[3]) m.SetTriangle(m.FaceCount(), o + f[0], o + f[2], o + f[1]);
            else m.SetQuad(m.FaceCount(), o + f[0], o + f[3], o + f[2], o + f[1]);
        }
    }
    if (solid)
        for (const auto& f : s.faces)
            for (int k = 0; k < 4; ++k) {
                const int a = f[size_t(k)], b = f[size_t((k + 1) % 4)];
                if (a == b) continue;
                static thread_local std::set<std::uint64_t> rim;
                if (&f == &s.faces.front() && k == 0) {
                    rim.clear();
                    for (const auto& [p, q] : s.rim) rim.insert(pack(p, q));
                }
                if (rim.count(pack(a, b))) m.SetQuad(m.FaceCount(), b, a, n + a, n + b);
            }
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    m.Compact();
    return m;
}

// The net of the result; `to`: each shape point's place in it.
static bool resultNet(const MembraneShape& s, double thickness, SubDNet& net, std::vector<int>* to, std::string* why)
{
    net = membraneNet(s, to);
    if (thickness > 0) {
        std::vector<std::array<int, 4>> f;
        for (const auto& F : net.faces) f.push_back({F[0], F[1], F[2], F.size() > 3 ? F[3] : F[2]});
        const auto normal = thicknessNormalsOf(net.pts, f);
        for (size_t i = 0; i < net.pts.size(); ++i) net.pts[i] -= thickness / 2 * normal[i];
        // The rim of each side stays an edge, as the cloth shown in the tool has it (a wall between two sharp edges):
        // each side's rim then runs as the rim of the membrane without a thickness does, through the places it is held
        // at, and a tip stays a tip on both sides. Left smooth, the wall was rounded off and the whole rim drew in:
        // a corner ended 4 to 6 short of its anchor (a sheet 78 wide, Thickness 2), where the tool showed it reach it.
        std::vector<std::pair<int, int>> rim;
        for (const auto& [e, uses] : net.edges())
            if (uses == 1) rim.push_back(e);
        const std::set<int> tips = net.corners;
        const int off = int(net.pts.size());  // (offsetNet: the other side's points come after these, in the same order)
        if (!offsetNet(net, thickness, normal, true, why)) return false;
        std::set<int> onRim;
        for (const auto& [a, b] : rim) {
            net.creases.insert(SubDNet::key(a, b)), net.creases.insert(SubDNet::key(a + off, b + off));
            onRim.insert(a), onRim.insert(b);
        }
        for (int v : tips)
            if (onRim.count(v)) net.creases.insert(SubDNet::key(v, v + off));  // the wall's edge at a tip
    }
    return true;
}

std::unique_ptr<ON_SubD> membraneSubD(const MembraneShape& s, double thickness, std::string* why)
{
    SubDNet net;
    if (!resultNet(s, thickness, net, nullptr, why)) return nullptr;
    return subdOfNet(net, nullptr, why);
}

std::vector<std::pair<int, int>> membraneLines(const MembraneShape& s)
{
    std::set<std::pair<int, int>> out;
    for (size_t f = 0; f < s.faces.size(); ++f)
        for (size_t k = 0; k < 4; ++k) {
            const int a = s.faces[f][k], b = s.faces[f][(k + 1) % 4];
            const auto &p = s.uv[f][k], &q = s.uv[f][(k + 1) % 4];
            auto along = [&](size_t c, double v) { return std::abs(p[c] - v) < 1e-9 && std::abs(q[c] - v) < 1e-9; };
            if (a != b && (along(0, 0) || along(0, 1) || along(1, 0) || along(1, 1))) out.insert(MembraneModel::key(a, b));
        }
    return {out.begin(), out.end()};
}

void keepMembraneLines(GenRecord& r, const ON_Geometry& g, const MembraneShape& s, double thickness)
{
    const auto* mesh = ON_Mesh::Cast(&g);
    const auto* subd = ON_SubD::Cast(&g);
    if (!mesh && !subd) return;
    // Where the shape's points are in the result, and the result's points there (joined to something else they are
    // numbered anew, so they are found by place).
    const size_t n = s.x.size();
    std::vector<std::vector<ON_3dPoint>> sides;
    if (subd) {
        SubDNet net;
        std::vector<int> to;
        if (!resultNet(s, thickness, net, &to, nullptr)) return;
        for (size_t off = 0; off < net.pts.size(); off += thickness > 0 ? net.pts.size() / 2 : net.pts.size()) {
            sides.emplace_back(n, ON_3dPoint::UnsetPoint);
            for (size_t i = 0; i < n; ++i)
                if (to[i] >= 0 && size_t(to[i]) + off < net.pts.size()) sides.back()[i] = net.pts[size_t(to[i]) + off];
        }
    } else {
        const auto normal = thickness > 0 ? thicknessNormalsOf(s.x, s.faces) : normalsOf(s.x, s.faces);
        for (double h : thickness > 0 ? std::vector<double>{thickness / 2, -thickness / 2} : std::vector<double>{0}) {
            sides.push_back(s.x);
            for (size_t i = 0; i < n; ++i) sides.back()[i] += h * normal[i];
        }
    }
    std::vector<std::tuple<double, ON_3dPoint, unsigned>> at;
    if (subd) {
        ON_SubDVertexIterator vit(*subd);
        for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) at.emplace_back(v->ControlNetPoint().x, v->ControlNetPoint(), v->m_id);
    } else {
        for (int i = 0; i < mesh->VertexCount(); ++i) at.emplace_back(mesh->Vertex(i).x, mesh->Vertex(i), unsigned(i));
    }
    std::sort(at.begin(), at.end(), [](const auto& a, const auto& b) { return std::get<0>(a) < std::get<0>(b); });
    const double tol = 1e-6 * g.BoundingBox().Diagonal().Length() + 1e-12;
    std::vector<double> list;
    const auto lines = membraneLines(s);
    for (const auto& side : sides) {
        std::map<int, int> found;
        auto id = [&](int i) {
            const auto [it, fresh] = found.try_emplace(i, -1);
            if (!fresh || !side[size_t(i)].IsValid()) return it->second;
            const ON_3dPoint p = side[size_t(i)];
            for (auto a = std::lower_bound(at.begin(), at.end(), p.x - tol, [](const auto& e, double x) { return std::get<0>(e) < x; });
                 a != at.end() && std::get<0>(*a) <= p.x + tol; ++a)
                if (std::get<1>(*a).DistanceTo(p) <= tol) return it->second = int(std::get<2>(*a));
            return -1;
        };
        for (const auto& [a, b] : lines)
            if (const int p = id(a), q = id(b); p >= 0 && q >= 0) list.push_back(p), list.push_back(q);
    }
    r.values["lines"] = 1;
    r.numbers.push_back(std::move(list));  // after the seams: membraneOfRecord stops before it
}

// ================================================================ changes

EdgeChain membraneEdgeChain(const MembraneModel& m, int a, int b)
{
    std::vector<std::vector<int>> f;
    for (const auto& q : m.faces) f.push_back({q.begin(), q.end()});
    return openChain(f, m.points.size(), a, b);
}

EdgeChain membraneInnerChain(const MembraneModel& m, int a, int b)
{
    std::map<int, std::set<int>> next;  // each point's neighbours
    std::map<Key, std::vector<int>> faces;
    for (size_t f = 0; f < m.faces.size(); ++f)
        for (size_t k = 0; k < 4; ++k) {
            const int p = m.faces[f][k], q = m.faces[f][(k + 1) % 4];
            if (p == q) continue;
            next[p].insert(q), next[q].insert(p);
            faces[MembraneModel::key(p, q)].push_back(int(f));
        }
    EdgeChain c;
    const auto first = faces.find(MembraneModel::key(a, b));
    if (first == faces.end() || first->second.size() != 2) return c;
    auto on = [&](int from, int at) {  // the edge straight across at a crossing of four; -1: it ends there
        if (next[at].size() != 4) return -1;
        const auto& mine = faces[MembraneModel::key(from, at)];
        for (int q : next[at]) {
            const auto& f = faces[MembraneModel::key(at, q)];
            if (q == from || f.size() != 2) continue;
            if (std::none_of(f.begin(), f.end(), [&](int x) { return std::count(mine.begin(), mine.end(), x) > 0; })) return q;
        }
        return -1;
    };
    c.pts = {a, b};
    auto run = [&](int from, int at) {
        std::vector<int> out;
        for (int q = on(from, at); q >= 0; q = on(from, at)) {
            if (q == a || q == b || std::count(out.begin(), out.end(), q)) {
                c.closed = q == a && from != a;
                break;
            }
            out.push_back(q), from = at, at = q;
        }
        return out;
    };
    const auto ahead = run(a, b);
    c.pts.insert(c.pts.end(), ahead.begin(), ahead.end());
    if (c.closed) return c;
    auto behind = run(b, a);
    c.closed = false;
    std::reverse(behind.begin(), behind.end());
    c.pts.insert(c.pts.begin(), behind.begin(), behind.end());
    return c;
}

std::set<int> membraneHole(const MembraneModel& m, int face)
{
    std::set<int> in;
    if (!m.holes.count(face)) return in;
    in.insert(face);
    if (!m.joinHoles) return in;
    std::map<Key, std::vector<int>> sides;
    for (const auto& [f, size] : m.holes)
        for (size_t k = 0; k < 4 && size_t(f) < m.faces.size(); ++k)
            if (const int a = m.faces[size_t(f)][k], b = m.faces[size_t(f)][(k + 1) % 4]; a != b) sides[MembraneModel::key(a, b)].push_back(f);
    for (bool more = true; more;) {
        more = false;
        for (const auto& [e, f] : sides)
            if (f.size() == 2 && in.count(f[0]) != in.count(f[1])) in.insert(f[0]), in.insert(f[1]), more = true;
    }
    return in;
}

EdgeChain bakeHole(MembraneModel& m, int face, std::map<int, int>* to)
{
    EdgeChain c;
    const std::set<int> all = membraneHole(m, face);
    if (all.empty()) return c;
    // A whole face keeps a narrow frame, so the cage holds together.
    MembraneModel only = m;
    std::erase_if(only.holes, [&](const auto& h) { return !all.count(h.first); });
    for (auto& [f, h] : only.holes) h = std::min(h, 92.0);
    std::vector<ON_3dPoint> pts = m.points;
    HoleCutter cutter(only, only.faces, pts, 1e9);
    std::vector<std::array<int, 4>> faces = m.faces;
    std::map<int, std::vector<std::pair<int, Piece>>> parts;
    std::set<int> gone;
    for (int f : all) {
        const auto ps = cutter.pieces(f, only.holes[f]);
        if (ps.empty()) gone.insert(f);
        for (size_t i = 0; i < ps.size(); ++i) {  // the first in the face's own place
            parts[f].push_back({i ? int(faces.size()) : f, ps[i]});
            if (i) faces.push_back(ps[i].q);
            else faces[size_t(f)] = ps[i].q;
        }
    }
    // Those with nothing left taken out, the ones after them moved down.
    std::vector<int> now(faces.size(), -1);  // where each face goes
    std::vector<std::array<int, 4>> kept;
    for (size_t f = 0; f < faces.size(); ++f)
        if (!gone.count(int(f))) now[f] = int(kept.size()), kept.push_back(faces[f]);
    faces = std::move(kept);
    for (auto& [f, ps] : parts)
        for (auto& [at, p] : ps) at = now[size_t(at)];
    if (faces.empty()) return c;
    // The anchors go to the piece of their face they lie on.
    std::vector<MembraneAnchor> anchors;
    for (MembraneAnchor a : m.anchors) {
        if (a.face < 0 || size_t(a.face) >= now.size()) continue;
        if (!all.count(a.face)) {
            a.face = now[size_t(a.face)];
            anchors.push_back(a);
            continue;
        }
        double best = 1e300;
        MembraneAnchor b = a;
        for (const auto& [f, p] : parts[a.face]) {
            auto far = [&](double s, double t) {
                const auto uv = uvAt(p, s, t);
                return std::hypot(uv[0] - a.u, uv[1] - a.v);
            };
            double u = 0, v = 0, d = 1e300;
            for (int i = 0; i <= 8; ++i)
                for (int j = 0; j <= 8; ++j)
                    if (const double x = far(i / 8.0, j / 8.0); x < d - 1e-12) d = x, u = i / 8.0, v = j / 8.0;
            for (double step = 1 / 16.0; step > 1e-7 && d > 1e-9; step /= 2)
                for (const auto& [x, y] : {std::pair{step, 0.0}, {-step, 0.0}, {0.0, step}, {0.0, -step}})
                    if (const double s = std::clamp(u + x, 0.0, 1.0), t = std::clamp(v + y, 0.0, 1.0); far(s, t) < d) d = far(s, t), u = s, v = t;
            if (d < best - 1e-9) best = d, b.face = f, b.u = u, b.v = v;
        }
        if (best < 1e299) anchors.push_back(b);
    }
    std::map<int, double> holes;
    for (const auto& [f, h] : m.holes)
        if (!all.count(f)) holes[now[size_t(f)]] = h;
    const int old = int(m.points.size());
    m.points = std::move(pts), m.faces = std::move(faces), m.anchors = std::move(anchors), m.holes = std::move(holes);
    if (to)
        for (size_t f = 0; f < now.size(); ++f) (*to)[int(f)] = now[f];
    // Its rim: an open edge between two of the new points (of this face, when it has one).
    std::map<Key, int> uses;
    for (const auto& q : m.faces)
        for (size_t k = 0; k < 4; ++k)
            if (q[k] != q[(k + 1) % 4]) ++uses[MembraneModel::key(q[k], q[(k + 1) % 4])];
    Key e = kNone;
    auto look = [&](int f) {
        for (const auto& [at, p] : parts[f])
            for (size_t k = 0; k < 4 && e == kNone; ++k)
                if (p.q[k] >= old && p.q[(k + 1) % 4] >= old && uses[MembraneModel::key(p.q[k], p.q[(k + 1) % 4])] == 1) e = {p.q[k], p.q[(k + 1) % 4]};
    };
    look(face);
    for (int f : all)
        if (e == kNone) look(f);
    if (e != kNone) c = membraneEdgeChain(m, e.first, e.second);
    return c;
}

bool bakeCuts(MembraneModel& m)
{
    if (m.cuts.empty()) return false;
    std::vector<ON_3dPoint> pts = m.points;
    const auto at = partedAtCuts(m, pts);
    std::map<Key, Key> to;  // each side of each face, as it runs: the points it has now
    for (size_t f = 0; f < at.size(); ++f)
        for (size_t k = 0; k < 4; ++k) {
            const int a = m.faces[f][k], b = m.faces[f][(k + 1) % 4];
            if (a != b && !m.cuts.count(MembraneModel::key(a, b))) to[{a, b}] = {at[f][k], at[f][(k + 1) % 4]}, to.emplace(Key{b, a}, Key{at[f][(k + 1) % 4], at[f][k]});
        }
    MembraneModel n = m;
    n.points = std::move(pts), n.faces = at;
    for (MembraneSeam& s : n.seams)
        for (size_t i = 0; i + 1 < s.chain.size(); ++i) {
            const auto it = to.find({s.chain[i], s.chain[i + 1]});
            if (it != to.end() && it->second != it->first) return false;  // a cut up to a joined edge stays a mark
        }
    n.fixedEdges.clear();
    for (const auto& [e, d] : m.fixedEdges) {
        const auto it = to.find(e);
        const Key now = it == to.end() ? e : it->second;
        n.fixedEdges[MembraneModel::key(now.first, now.second)] = now.first < now.second ? d : std::make_pair(d.second, d.first);
    }
    // One whose two sides still have the same points (a single section inside the cloth) has no edges of its own yet.
    n.cuts.clear();
    for (const Key& c : m.cuts) {
        std::set<Key> sides;
        int faces = 0;
        for (size_t f = 0; f < at.size(); ++f)
            for (size_t k = 0; k < 4; ++k)
                if (m.faces[f][k] != m.faces[f][(k + 1) % 4] && MembraneModel::key(m.faces[f][k], m.faces[f][(k + 1) % 4]) == c) ++faces, sides.insert(MembraneModel::key(at[f][k], at[f][(k + 1) % 4]));
        if (faces > 1 && sides.size() == 1) n.cuts.insert(*sides.begin());
    }
    if (n.cuts == m.cuts) return false;
    m = std::move(n);
    return true;
}

int appendMembrane(MembraneModel& m, const MembraneModel& o)
{
    const int dp = int(m.points.size()), df = int(m.faces.size());
    m.points.insert(m.points.end(), o.points.begin(), o.points.end());
    for (auto f : o.faces) {
        for (int& v : f) v += dp;
        m.faces.push_back(f);
    }
    for (auto a : o.anchors) a.face += df, m.anchors.push_back(a);
    if (m.shape.size() < o.shape.size()) m.shape.resize(o.shape.size());
    for (size_t k = 0; k < o.shape.size(); ++k) m.shape[k].insert(m.shape[k].end(), o.shape[k].begin(), o.shape[k].end());  // (found by place, not by number)
    for (const auto& [e, d] : o.fixedEdges) m.fixedEdges[{e.first + dp, e.second + dp}] = d;
    for (const auto& [f, h] : o.holes) m.holes[f + df] = h;
    for (const auto& e : o.cuts) m.cuts.insert({e.first + dp, e.second + dp});
    for (auto s : o.seams) {
        for (int& v : s.chain) v += dp;
        m.seams.push_back(std::move(s));
    }
    m.smooth = m.smooth && o.smooth;
    return dp;
}

static bool bridgeOneWay(MembraneModel& m, const EdgeChain& a, const EdgeChain& b, int rows, std::string* why, bool otherWay, bool* twists);

bool bridgeMembrane(MembraneModel& m, const EdgeChain& a, const EdgeChain& b, int rows, std::string* why, bool otherWay, bool* usedOther)
{
    const std::set<int> A(a.pts.begin(), a.pts.end());
    if (std::any_of(b.pts.begin(), b.pts.end(), [&](int v) { return A.count(v) > 0; })) {
        if (why) *why = tr("The two edges share a point: pick edges that lie apart.");
        return false;
    }
    // Two edges of one cloth can be joined one way round only: the other gives a cloth with no two sides. The way the
    // points meet best may be that one (two edges side by side, each running the same way round the cloth).
    bool twists = false;
    if (usedOther) *usedOther = otherWay;
    if (bridgeOneWay(m, a, b, rows, why, otherWay, &twists)) return true;
    if (!twists) return false;
    std::string second;
    if (!bridgeOneWay(m, a, b, rows, &second, !otherWay, &twists)) return false;  // `why`: the first way's
    if (usedOther) *usedOther = !otherWay;
    if (why) why->clear();
    return true;
}

static bool bridgeOneWay(MembraneModel& m, const EdgeChain& a, const EdgeChain& b, int rows, std::string* why, bool otherWay, bool* twists)
{
    *twists = false;
    SubDNet net;
    net.pts = m.points;
    for (const auto& f : m.faces) {
        net.faces.push_back({f[0], f[1], f[2]});
        if (f[3] != f[2]) net.faces.back().push_back(f[3]);
    }
    const auto made = bridgeChains(net, a, b, rows, why, otherWay);
    if (made.empty()) return false;
    // Which way the new faces face: against the cloth's at side a; and the other side's, when it is a separate cloth and
    // faces the other way, is turned over.
    auto runs = [&](const auto& f, int p, int q) {
        const size_t n = f.size();
        for (size_t k = 0; k < n; ++k)
            if (f[k] == p && f[(k + 1) % n] == q) return true;
        return false;
    };
    auto clash = [&](const EdgeChain& c) {  // a new face and an old one run the same way along it
        for (size_t i = 0; i + 1 < c.pts.size(); ++i)
            for (const auto& [p, q] : {Key{c.pts[i], c.pts[i + 1]}, Key{c.pts[i + 1], c.pts[i]}}) {
                bool o = false, n = false;
                for (const auto& f : m.faces) o = o || runs(f, p, q);
                for (int f : made) n = n || runs(net.faces[size_t(f)], p, q);
                if (o && n) return true;
            }
        return false;
    };
    if (clash(a))
        for (int f : made) std::reverse(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
    if (clash(b)) {
        std::vector<int> part(m.points.size());
        std::iota(part.begin(), part.end(), 0);
        for (const auto& f : m.faces)
            for (int k = 1; k < 4; ++k) part[size_t(rootOf(part, f[size_t(k)]))] = rootOf(part, f[0]);
        const int side = rootOf(part, b.pts[0]);
        if (side == rootOf(part, a.pts[0])) {
            if (why) *why = tr("That would twist the membrane so that it has no two sides.");
            *twists = true;
            return false;
        }
        for (size_t f = 0; f < m.faces.size(); ++f) {
            auto& F = m.faces[f];
            if (rootOf(part, F[0]) != side) continue;
            F = {F[0], F[3], F[2], F[1]};
            for (auto& x : m.anchors)
                if (x.face == int(f)) std::swap(x.u, x.v);
        }
    }
    m.points = net.pts;
    for (int f : made) {
        const auto& F = net.faces[size_t(f)];
        m.faces.push_back({F[0], F[1], F[2], F.size() > 3 ? F[3] : F[2]});
    }
    return true;
}

// ================================================================ joined to something else

bool seamOfEdge(const ON_Geometry& g, int part, MembraneSeam& out, std::string* why)
{
    out.curve.clear(), out.across.clear();
    auto no = [&](const std::string& w) {
        if (why) *why = w;
        return false;
    };
    const int count = 256;
    const ON_Brep* b = ON_Brep::Cast(&g);
    std::unique_ptr<ON_Brep> own;
    if (const ON_Surface* s = ON_Surface::Cast(&g); s && !b) own.reset(s->BrepForm()), b = own.get();
    if (b) {
        if (part < 0 || part >= b->m_E.Count()) return no(tr("Pick an open edge of a surface, SubD or mesh."));
        const ON_BrepEdge& e = b->m_E[part];
        if (e.m_ti.Count() != 1) return no(tr("That edge is not open: two faces already meet there."));
        const ON_BrepTrim& trim = b->m_T[e.m_ti[0]];
        const ON_BrepFace* f = trim.Face();
        out.closed = e.IsClosed();
        std::vector<double> len{0};
        const int fine = 4 * count;
        std::vector<ON_3dPoint> p;
        for (int i = 0; i <= fine; ++i) {
            p.push_back(e.PointAt(e.Domain().ParameterAt(double(i) / fine)));
            if (i) len.push_back(len.back() + p[size_t(i)].DistanceTo(p[size_t(i - 1)]));
        }
        for (int i = 0; i <= count; ++i) {
            const double want = len.back() * i / count;
            size_t k = size_t(std::lower_bound(len.begin(), len.end(), want) - len.begin());
            k = std::clamp(k, size_t(1), size_t(fine));
            const double d = len[k] - len[k - 1], at = (double(k - 1) + (d > 0 ? (want - len[k - 1]) / d : 0)) / fine;
            const double t = e.Domain().ParameterAt(at);
            out.curve.push_back(e.PointAt(t));
            double u = 0, v = 0;
            const double tt = trim.Domain().ParameterAt(trim.m_bRev3d ? 1 - at : at);
            const ON_3dPoint q = trim.PointAt(tt);
            u = q.x, v = q.y;
            ON_3dPoint P;
            ON_3dVector Su, Sv, N, T = e.TangentAt(t);
            if (f) f->SurfaceOf()->EvNormal(u, v, P, Su, Sv, N);
            ON_3dVector a = ON_CrossProduct(N, T);
            const ON_3dVector w = trim.TangentAt(tt);
            if (a * (-w.y * Su + w.x * Sv) > 0) a = -a;  // the face lies to the left of its trim
            if (!a.Unitize()) a = out.across.empty() ? ON_3dVector::ZeroVector : out.across.back();
            out.across.push_back(a);
        }
        return true;
    }
    // A SubD or a mesh: the open chain through the edge, read off its mesh.
    ON_Mesh mesh;
    std::vector<ON_3dPoint> line;
    if (const ON_SubD* s = ON_SubD::Cast(&g)) {
        const SubDNet net = subdNet(*s);
        const SubDIndex index = subdIndex(*s);
        const auto [p, q] = index.edge(unsigned(part));
        if (p < 0) return no(tr("Pick an open edge of a surface, SubD or mesh."));
        const EdgeChain c = openChain(net.faces, net.pts.size(), p, q);
        if (c.pts.empty()) return no(tr("That edge is not open: two faces already meet there."));
        out.closed = c.closed;
        const SubDShown shown = subdSmoothShown(*s, 4);
        mesh = shown.mesh;
        const size_t n = c.pts.size();
        for (size_t i = 0; i + (c.closed ? 0 : 1) < n; ++i) {
            const unsigned id = index.edgeId(c.pts[i], c.pts[(i + 1) % n]);
            std::vector<ON_3dPoint> w;
            for (size_t k = 0; k < shown.wire.size() && w.empty(); ++k)
                if (shown.wireOwner[k] == id) w = shown.wire[k];
            if (w.size() < 2) return no(tr("Pick an open edge of a surface, SubD or mesh."));
            const ON_3dPoint from = net.pts[size_t(c.pts[i])];
            const bool back = line.empty() ? w.back().DistanceTo(from) < w.front().DistanceTo(from) : w.back().DistanceTo(line.back()) < w.front().DistanceTo(line.back());
            if (back) std::reverse(w.begin(), w.end());
            line.insert(line.end(), w.begin() + (line.empty() ? 0 : 1), w.end());
        }
    } else if (const ON_Mesh* m = ON_Mesh::Cast(&g)) {
        const auto& top = m->Topology();
        if (part < 0 || part >= top.TopEdgeCount()) return no(tr("Pick an open edge of a surface, SubD or mesh."));
        const SubDNet net = netOfMesh(*m);
        mesh = *m;
        auto of = [&](int end) {
            const ON_3dPoint p = top.TopVertexPoint(top.m_tope[part].m_topvi[end]);
            int best = 0;
            for (size_t i = 0; i < net.pts.size(); ++i)
                if (net.pts[i].DistanceTo(p) < net.pts[size_t(best)].DistanceTo(p)) best = int(i);
            return best;
        };
        const EdgeChain c = openChain(net.faces, net.pts.size(), of(0), of(1));
        if (c.pts.empty()) return no(tr("That edge is not open: two faces already meet there."));
        out.closed = c.closed;
        for (int v : c.pts) line.push_back(net.pts[size_t(v)]);
        if (c.closed) line.push_back(line.front());
    } else {
        return no(tr("Pick an open edge of a surface, SubD or mesh."));
    }
    if (line.size() < 2) return no(tr("Pick an open edge of a surface, SubD or mesh."));
    mesh.ComputeFaceNormals();
    mesh.ComputeVertexNormals();
    std::vector<double> len{0};
    for (size_t i = 1; i < line.size(); ++i) len.push_back(len.back() + line[i].DistanceTo(line[i - 1]));
    for (int i = 0; i <= count; ++i) {
        const double want = len.back() * i / count;
        const size_t k = std::clamp(size_t(std::lower_bound(len.begin(), len.end(), want) - len.begin()), size_t(1), line.size() - 1);
        const double d = len[k] - len[k - 1], f = d > 0 ? (want - len[k - 1]) / d : 0;
        const ON_3dPoint p = (1 - f) * line[k - 1] + f * line[k];
        ON_3dVector T = line[k] - line[k - 1];
        int near = 0;
        for (int v = 1; v < mesh.VertexCount(); ++v)
            if (mesh.Vertex(v).DistanceTo(p) < mesh.Vertex(near).DistanceTo(p)) near = v;
        int face = 0;
        double best = 1e300;
        for (int F = 0; F < mesh.FaceCount(); ++F) {
            const ON_MeshFace& q = mesh.m_F[F];
            const ON_3dPoint c = (mesh.Vertex(q.vi[0]) + mesh.Vertex(q.vi[1]) + mesh.Vertex(q.vi[2]) + mesh.Vertex(q.vi[3])) / 4;
            if (const double D = c.DistanceTo(p); D < best) best = D, face = F;
        }
        const ON_MeshFace& q = mesh.m_F[face];
        const ON_3dPoint c = (mesh.Vertex(q.vi[0]) + mesh.Vertex(q.vi[1]) + mesh.Vertex(q.vi[2]) + mesh.Vertex(q.vi[3])) / 4;
        ON_3dVector a = ON_CrossProduct(ON_3dVector(mesh.m_N[near]), T);
        if (a * (c - p) > 0) a = -a;
        if (!a.Unitize()) a = out.across.empty() ? ON_3dVector::ZeroVector : out.across.back();
        out.curve.push_back(p), out.across.push_back(a);
    }
    return true;
}

bool attachMembrane(MembraneModel& m, const EdgeChain& c, MembraneSeam seam, std::string* why)
{
    if (c.pts.size() < 2 || seam.curve.size() < 2) {
        if (why) *why = tr("Pick an open edge of the membrane first.");
        return false;
    }
    if (c.closed != seam.closed) {
        if (why) *why = c.closed ? tr("A hole's rim needs an edge that closes on itself.") : tr("That edge closes on itself: join a hole's rim to it.");
        return false;
    }
    // Which way round, and for a closed one where to begin.
    const size_t n = seam.curve.size() - 1;
    std::vector<ON_3dPoint> at;
    double all = 0, l = 0;
    std::vector<int> pts = c.pts;
    if (c.closed) pts.push_back(pts.front());
    for (size_t i = 0; i + 1 < pts.size(); ++i) all += m.points[size_t(pts[i])].DistanceTo(m.points[size_t(pts[i + 1])]);
    std::vector<std::pair<double, ON_3dPoint>> places;
    for (size_t i = 0; i < pts.size(); ++i) {
        if (i) l += m.points[size_t(pts[i])].DistanceTo(m.points[size_t(pts[i - 1])]);
        places.push_back({all > 0 ? l / all : 0, m.points[size_t(pts[i])]});
    }
    double best = 1e300;
    bool flip = false;
    size_t start = 0;
    for (int f = 0; f < 2; ++f)
        for (size_t s = 0; s < (c.closed ? n : 1); ++s) {
            double d = 0;
            for (const auto& [t, p] : places) {
                size_t i = std::min(size_t(std::lround(t * double(n))), n);
                if (f) i = n - i;
                d += p.DistanceToSquared(seam.curve[c.closed ? (i + s) % n : i]);
            }
            if (d < best) best = d, flip = f, start = s;
        }
    std::vector<ON_3dPoint> curve;
    std::vector<ON_3dVector> across;
    for (size_t i = 0; i <= n; ++i) {
        size_t k = flip ? n - i : i;
        if (c.closed) k = (k + start) % n;
        curve.push_back(seam.curve[k]);
        if (seam.across.size() == seam.curve.size()) across.push_back(seam.across[k]);
    }
    seam.curve = std::move(curve), seam.across = std::move(across);
    seam.chain = c.pts;
    const std::set<int> on(c.pts.begin(), c.pts.end());
    std::erase_if(m.seams, [&](const MembraneSeam& s) { return std::count_if(s.chain.begin(), s.chain.end(), [&](int v) { return on.count(v) > 0; }) > 1; });
    for (size_t i = 0; i + 1 < pts.size(); ++i) m.fixedEdges.erase(MembraneModel::key(pts[i], pts[i + 1]));
    std::erase_if(m.anchors, [&](const MembraneAnchor& a) {
        const bool u0 = a.u < 1e-6, u1 = a.u > 1 - 1e-6, v0 = a.v < 1e-6, v1 = a.v > 1 - 1e-6;
        const auto& f = m.faces[size_t(a.face)];
        for (int k = 0; k < 4; ++k) {
            const bool side = k == 0 ? v0 : k == 1 ? u1 : k == 2 ? v1 : u0;
            const bool from = side && (k == 0 ? u0 : k == 1 ? v0 : k == 2 ? u1 : v1), to = side && (k == 0 ? u1 : k == 1 ? v1 : k == 2 ? u0 : v0);
            const int p = f[size_t(k)], q = f[size_t((k + 1) % 4)];
            if ((from && on.count(p)) || (to && on.count(q)) || (side && on.count(p) && on.count(q))) return true;
        }
        return false;
    });
    m.seams.push_back(std::move(seam));
    return true;
}

std::unique_ptr<ON_Geometry> joinMembrane(const MembraneModel& m, const MembraneShape& s, const std::vector<std::shared_ptr<const ON_Geometry>>& others,
                                          bool asMesh, double tol, std::string* why)
{
    auto no = [&](const std::string& w) -> std::unique_ptr<ON_Geometry> {
        if (why) *why = w;
        return nullptr;
    };
    bool subds = !asMesh, meshes = asMesh, breps = !asMesh;
    for (const auto& g : others) {
        const bool surface = ON_Brep::Cast(g.get()) || ON_Surface::Cast(g.get());
        subds = subds && ON_SubD::Cast(g.get()), meshes = meshes && ON_Mesh::Cast(g.get()), breps = breps && surface;
    }
    if (subds || meshes) {
        std::vector<int> to;
        SubDNet net;
        if (asMesh) {
            net.pts = s.x;
            for (const auto& f : s.faces) {
                net.faces.push_back({f[0], f[1], f[2]});
                if (f[3] != f[2]) net.faces.back().push_back(f[3]);
            }
            to.resize(net.pts.size());
            std::iota(to.begin(), to.end(), 0);
        } else {
            net = membraneNet(s, &to);
        }
        std::vector<std::unique_ptr<ON_SubD>> finer(others.size());
        std::vector<int> offset(others.size(), -1);
        std::vector<SubDNet> theirs(others.size());
        for (size_t S = 0; S < m.seams.size(); ++S) {
            const MembraneSeam& seam = m.seams[S];
            if (seam.object < 0 || seam.object >= int(others.size()) || s.seamColumns[S].size() < 2 || s.seamColumns[S][0].size() < 3) continue;
            const size_t O = size_t(seam.object);
            auto chainOf = [&](const SubDNet& n) {  // the open edge nearest the middle of the seam, and on either way
                const ON_3dPoint mid = seam.curve[seam.curve.size() / 2];
                std::pair<int, int> e{-1, -1};
                double best = 1e300;
                for (const auto& [ab, uses] : n.edges()) {
                    if (uses != 1) continue;
                    double t = 0;
                    const ON_Line l(n.pts[size_t(ab.first)], n.pts[size_t(ab.second)]);
                    l.ClosestPointTo(mid, &t);
                    const double d = l.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(mid);
                    if (d < best) best = d, e = ab;
                }
                return e.first < 0 ? EdgeChain() : openChain(n.faces, n.pts.size(), e.first, e.second);
            };
            if (offset[O] < 0) {
                if (const ON_Mesh* o = ON_Mesh::Cast(others[O].get())) {
                    theirs[O] = netOfMesh(*o);
                } else {
                    // As fine as the cloth along the seam: a SubD divided evenly keeps its shape.
                    finer[O] = std::make_unique<ON_SubD>(*ON_SubD::Cast(others[O].get()));
                    const double want = double(s.seamColumns[S].size());
                    theirs[O] = subdNet(*finer[O]);
                    for (int k = 0; k < 5 && theirs[O].faces.size() < 60000; ++k) {
                        const double has = double(chainOf(theirs[O]).pts.size());
                        if (has < 2 || has * 1.45 > want) break;
                        if (!finer[O]->GlobalSubdivide(1u)) break;
                        theirs[O] = subdNet(*finer[O]);
                    }
                }
            }
            EdgeChain a = chainOf(theirs[O]);
            if (a.pts.size() < 2 || a.closed != seam.closed) return no(tr("The edge it was joined to has changed."));
            if (offset[O] < 0) offset[O] = net.append(theirs[O]);
            for (int& v : a.pts) v += offset[O];
            std::set<int> rim;
            EdgeChain b;
            b.closed = seam.closed;
            for (const auto& c : s.seamColumns[S]) rim.insert(to[size_t(c[0])]), b.pts.push_back(to[size_t(c[1])]);
            std::vector<std::vector<int>> keep;  // the first row of the cloth made again from their edge
            for (auto& f : net.faces)
                if (std::none_of(f.begin(), f.end(), [&](int v) { return rim.count(v) > 0; })) keep.push_back(std::move(f));
            net.faces = std::move(keep);
            for (int v : a.pts) net.corners.erase(v);
            for (int v : {a.pts.front(), a.pts.back()})
                if (!a.closed) net.corners.insert(v);
            if (bridgeChains(net, a, b, 1, why).empty()) return nullptr;
        }
        orientFaces(net);
        net.compact();
        if (!asMesh) return subdOfNet(net, nullptr, why);
        auto out = std::make_unique<ON_Mesh>();
        for (size_t i = 0; i < net.pts.size(); ++i) out->SetVertex(int(i), net.pts[i]);
        for (const auto& f : net.faces) {
            if (f.size() == 4) out->SetQuad(out->FaceCount(), f[0], f[1], f[2], f[3]);
            else
                for (size_t k = 1; k + 1 < f.size(); ++k) out->SetTriangle(out->FaceCount(), f[0], f[k], f[k + 1]);
        }
        out->ComputeFaceNormals();
        out->ComputeVertexNormals();
        out->Compact();
        return out;
    }
    if (!breps) return no(tr("A SubD joins a SubD, a mesh a mesh, and a SubD membrane a surface: they stay separate objects."));
    const auto subd = membraneSubD(s, 0, why);
    const auto own = subd ? subdToBrep(*subd, tol, nullptr, why, true) : nullptr;
    if (!own) return nullptr;
    std::vector<std::unique_ptr<ON_Brep>> theirs;
    for (const auto& g : others) {
        const ON_Brep* b = ON_Brep::Cast(g.get());
        theirs.emplace_back(b ? new ON_Brep(*b) : ON_Surface::Cast(g.get())->BrepForm());
    }
    double off = tol;
    for (const MembraneSeam& seam : m.seams) {
        if (seam.object < 0 || seam.object >= int(theirs.size())) continue;
        double length = 0;
        for (size_t i = 1; i < seam.curve.size(); ++i) length += seam.curve[i].DistanceTo(seam.curve[i - 1]);
        auto far = [&](const ON_3dPoint& p) {
            double d = 1e300;
            for (size_t i = 1; i < seam.curve.size(); ++i) {
                const ON_Line l(seam.curve[i - 1], seam.curve[i]);
                double t = 0;
                l.ClosestPointTo(p, &t);
                d = std::min(d, l.PointAt(std::clamp(t, 0.0, 1.0)).DistanceTo(p));
            }
            return d;
        };
        // How far the cloth's own edges on the seam are from it.
        const double allow = 0.004 * length;
        for (int e = 0; e < own->m_E.Count(); ++e) {
            const ON_BrepEdge& E = own->m_E[e];
            if (E.m_ti.Count() != 1) continue;
            double most = 0;
            for (int i = 0; i <= 16; ++i) most = std::max(most, far(E.PointAt(E.Domain().ParameterAt(i / 16.0))));
            if (most > allow) continue;
            off = std::max(off, 1.2 * most);
        }
    }
    std::vector<const ON_Brep*> in{own.get()};
    for (const auto& b : theirs) in.push_back(b.get());
    JoinBrepsResult r = joinBreps(in, off);
    for (size_t i = 0; i < r.breps.size(); ++i)
        if (r.used[i].size() == in.size()) return std::move(r.breps[i]);
    return no(tr("The edges do not meet closely enough to join; a higher Density brings them closer."));
}

// ================================================================ the record

GenRecord membraneRecord(const MembraneModel& m)
{
    GenRecord r;
    r.command = "Membrane";
    r.values = {{"density", double(m.s.density)}, {"elasticity", m.s.elasticity}, {"tightness", m.s.tightness}, {"neck", m.s.neck}, {"smooth", m.smooth ? 1.0 : 0.0}, {"join_holes", m.joinHoles ? 1.0 : 0.0}};
    r.points.push_back(m.points);
    r.points.emplace_back();
    r.numbers.resize(5);
    for (const auto& f : m.faces)
        for (int v : f) r.numbers[0].push_back(v);
    for (const auto& a : m.anchors) r.points[1].push_back(a.at), r.numbers[1].insert(r.numbers[1].end(), {double(a.face), a.u, a.v});
    for (const auto& [e, d] : m.fixedEdges)
        r.numbers[2].insert(r.numbers[2].end(), {double(e.first), double(e.second), d.first.x, d.first.y, d.first.z, d.second.x, d.second.y, d.second.z});
    for (const auto& [f, h] : m.holes) r.numbers[3].insert(r.numbers[3].end(), {double(f), h});
    for (const auto& e : m.cuts) r.numbers[4].insert(r.numbers[4].end(), {double(e.first), double(e.second)});
    for (const auto& s : m.seams) {
        std::vector<double> n{s.closed ? 1.0 : 0.0, s.width, double(s.object), double(s.part)};
        for (int v : s.chain) n.push_back(v);
        r.numbers.push_back(std::move(n));
        r.points.push_back(s.curve);
        r.points.emplace_back();
        for (const auto& v : s.across) r.points.back().push_back(ON_3dPoint(v));
    }
    if (m.keepShape) {
        // A list of numbers after the seams' (and before the lines keepMembraneLines adds last): seven for each point,
        // which division it is of, where that division puts it and where the edited net has it. The lists of points
        // stay two for each seam: by their count a reader knows where the seams end (a build from before this stops
        // there too).
        r.values["keep_shape"] = 1;
        std::vector<double> list;
        for (size_t k = 0; k < m.shape.size(); ++k)
            for (const auto& [from, to] : m.shape[k]) list.insert(list.end(), {double(k), from.x, from.y, from.z, to.x, to.y, to.z});
        r.numbers.push_back(std::move(list));
    }
    return r;
}

MembraneModel membraneOfRecord(const GenRecord& r)
{
    MembraneModel m;
    if (r.command != "Membrane" || r.points.size() < 2 || r.numbers.size() < 5) return m;
    const ON_Xform& x = r.moved;
    const double scale = std::cbrt(std::abs(x.Determinant()));
    m.s.density = int(r.value("density", 8)), m.s.elasticity = r.value("elasticity", 40), m.s.tightness = r.value("tightness"), m.s.neck = r.value("neck", 20);
    m.smooth = r.value("smooth") > 0;
    m.joinHoles = r.value("join_holes") > 0;  // (without it: made before holes joined)
    for (const auto& p : r.points[0]) m.points.push_back(x * p);
    const int np = int(m.points.size());
    auto ok = [&](double v) { return v >= 0 && v < np; };
    const auto& n = r.numbers;
    for (size_t i = 0; i + 3 < n[0].size(); i += 4) {
        if (!ok(n[0][i]) || !ok(n[0][i + 1]) || !ok(n[0][i + 2]) || !ok(n[0][i + 3])) return {};
        m.faces.push_back({int(n[0][i]), int(n[0][i + 1]), int(n[0][i + 2]), int(n[0][i + 3])});
    }
    for (size_t i = 0; i < r.points[1].size() && 3 * i + 2 < n[1].size(); ++i)
        m.anchors.push_back({int(n[1][3 * i]), n[1][3 * i + 1], n[1][3 * i + 2], x * r.points[1][i]});
    for (size_t i = 0; i + 7 < n[2].size(); i += 8)
        m.fixedEdges[{int(n[2][i]), int(n[2][i + 1])}] = {x * ON_3dVector(n[2][i + 2], n[2][i + 3], n[2][i + 4]), x * ON_3dVector(n[2][i + 5], n[2][i + 6], n[2][i + 7])};
    for (size_t i = 0; i + 1 < n[3].size(); i += 2) m.holes[int(n[3][i])] = n[3][i + 1];
    for (size_t i = 0; i + 1 < n[4].size(); i += 2) m.cuts.insert({int(n[4][i]), int(n[4][i + 1])});
    for (size_t i = 5; i < n.size() && n[i].size() >= 6 && 2 * (i - 5) + 3 < r.points.size(); ++i) {
        MembraneSeam s;
        s.closed = n[i][0] > 0, s.width = n[i][1] * scale;
        s.object = int(n[i][2]), s.part = int(n[i][3]);
        for (size_t k = 4; k < n[i].size(); ++k)
            if (ok(n[i][k])) s.chain.push_back(int(n[i][k]));
        for (const auto& p : r.points[2 * (i - 5) + 2]) s.curve.push_back(x * p);
        for (const auto& p : r.points[2 * (i - 5) + 3]) {
            ON_3dVector v = x * ON_3dVector(p);
            v.Unitize();
            s.across.push_back(v);
        }
        m.seams.push_back(std::move(s));
    }
    if (r.value("keep_shape") > 0) {
        m.keepShape = true;
        const size_t at = 5 + (r.points.size() - 2) / 2;  // after the seams' lists
        if (at < n.size() && n[at].size() % 7 == 0)
            for (size_t i = 0; i + 6 < n[at].size(); i += 7) {
                const double k = n[at][i];
                if (!(k >= 0 && k < 16)) continue;
                if (m.shape.size() <= size_t(k)) m.shape.resize(size_t(k) + 1);
                m.shape[size_t(k)].push_back({x * ON_3dPoint(n[at][i + 1], n[at][i + 2], n[at][i + 3]), x * ON_3dPoint(n[at][i + 4], n[at][i + 5], n[at][i + 6])});
            }
    }
    return m;
}

}  // namespace dn
