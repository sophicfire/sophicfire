// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 72G (docs/commands/batch72_node_ecosystem.md, 72G 网格工艺和结构网): mesh craft, unfolding and lattices. See
// MeshCraft.h. Our own code, from the textbook descriptions named there.
#include "core/nodes/MeshCraft.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>

#include "core/FlatLayout.h"

namespace dn::nodes::craft {

namespace {

ON_3dVector unit(ON_3dVector v)
{
    if (!v.Unitize()) return ON_3dVector::ZeroVector;
    return v;
}

ON_3dVector anyPerpendicular(const ON_3dVector& n)
{
    ON_3dVector a = std::fabs(n.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis;
    ON_3dVector p = ON_CrossProduct(n, a);
    p.Unitize();
    return p;
}

// v turned about the unit axis by angle (Rodrigues).
ON_3dVector turned(const ON_3dVector& v, const ON_3dVector& axis, double angle)
{
    const double c = std::cos(angle), s = std::sin(angle);
    return v * c + ON_CrossProduct(axis, v) * s + axis * ((axis * v) * (1 - c));
}

long long edgeKey(int a, int b) { return a < b ? ((long long)a << 32) | (unsigned)b : ((long long)b << 32) | (unsigned)a; }

// A hash of points in cells of `cell`, to find the ones near a place.
struct PointHash {
    double cell = 1;
    std::unordered_map<long long, std::vector<int>> cells;
    explicit PointHash(double c) : cell(c > 0 ? c : 1) {}
    long long key(int i, int j, int k) const { return ((long long)(i & 0x1FFFFF) << 42) | ((long long)(j & 0x1FFFFF) << 21) | (long long)(k & 0x1FFFFF); }
    void cellOf(const ON_3dPoint& p, int& i, int& j, int& k) const
    {
        i = int(std::floor(p.x / cell)), j = int(std::floor(p.y / cell)), k = int(std::floor(p.z / cell));
    }
    void add(const ON_3dPoint& p, int id)
    {
        int i, j, k;
        cellOf(p, i, j, k);
        cells[key(i, j, k)].push_back(id);
    }
    // Ids in the cells within `reach` cells of p.
    template <class F>
    void near(const ON_3dPoint& p, int reach, F f) const
    {
        int i, j, k;
        cellOf(p, i, j, k);
        for (int a = -reach; a <= reach; ++a)
            for (int b = -reach; b <= reach; ++b)
                for (int c = -reach; c <= reach; ++c) {
                    const auto it = cells.find(key(i + a, j + b, k + c));
                    if (it == cells.end()) continue;
                    for (int id : it->second) f(id);
                }
    }
};

// Points of the mesh about `spacing` apart, picked in a random order (dart throwing on the points).
std::vector<int> spreadPoints(const PolyMesh& pm, double spacing, long long seed)
{
    std::vector<int> order(pm.v.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
    Rand r(seed);
    for (size_t i = order.size(); i > 1; --i) std::swap(order[i - 1], order[size_t(r.next() % i)]);
    PointHash h(spacing);
    std::vector<int> kept;
    for (int i : order) {
        bool free = true;
        h.near(pm.v[size_t(i)], 1, [&](int j) {
            if (free && pm.v[size_t(i)].DistanceTo(pm.v[size_t(j)]) < spacing) free = false;
        });
        if (!free) continue;
        h.add(pm.v[size_t(i)], i);
        kept.push_back(i);
    }
    return kept;
}

}  // namespace

// ---------------------------------------------------------------- shared helpers

double meanEdge(const PolyMesh& pm)
{
    const PolyEdges e = polyEdges(pm);
    if (e.ends.empty()) return 0;
    double s = 0;
    for (const auto& [a, b] : e.ends) s += pm.v[size_t(a)].DistanceTo(pm.v[size_t(b)]);
    return s / double(e.ends.size());
}

PolyMesh trianglesOf(const PolyMesh& pm)
{
    bool all = true;
    for (const auto& f : pm.f) all = all && f.size() == 3;
    if (all) return pm;
    return triangulatePoly(pm);
}

int refineTo(PolyMesh& pm, double edge, double maxFaces)
{
    int levels = 0;
    while (edge > 0 && meanEdge(pm) > edge && double(pm.f.size()) * 4 <= maxFaces) {
        const std::vector<int> before = pm.parent;
        PolyMesh next = triangleSplit(pm, 1);
        for (int& p : next.parent) p = p >= 0 && size_t(p) < before.size() ? before[size_t(p)] : p;
        pm = std::move(next);
        ++levels;
    }
    return levels;
}

std::vector<ON_3dVector> normalsAt(const PolyMesh& pm) { return pointNormals(pm); }

std::vector<ON_2dPoint> roundProfile(double r, int sides)
{
    std::vector<ON_2dPoint> p;
    for (int i = 0; i < sides; ++i) p.push_back(ON_2dPoint(r * std::cos(2 * ON_PI * i / sides), r * std::sin(2 * ON_PI * i / sides)));
    return p;
}

std::vector<ON_2dPoint> ribbonProfile(double width, double thickness)
{
    const double w = width / 2, t = thickness / 2;
    return {ON_2dPoint(-w, -t), ON_2dPoint(w, -t), ON_2dPoint(w, t), ON_2dPoint(-w, t)};
}

ON_Polyline smoothPolyline(const ON_Polyline& p, int per, bool closed)
{
    const int n = p.Count();
    if (n < 3 || per < 2) return p;
    auto at = [&](int i) -> ON_3dPoint {
        if (closed) return p[((i % n) + n) % n];
        if (i < 0) return p[0] + (p[0] - p[1]);
        if (i >= n) return p[n - 1] + (p[n - 1] - p[n - 2]);
        return p[i];
    };
    ON_Polyline out;
    const int segs = closed ? n : n - 1;
    for (int i = 0; i < segs; ++i) {
        const ON_3dPoint p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
        for (int k = 0; k < per; ++k) {
            const double t = double(k) / per, t2 = t * t, t3 = t2 * t;
            const ON_3dPoint q = 0.5 * ((2 * p1) + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t2 + (3 * p1 - p0 - 3 * p2 + p3) * t3);
            out.Append(q);
        }
    }
    if (!closed) out.Append(p[n - 1]);
    return out;
}

void sweep(ON_Mesh& out, const ON_Polyline& line, const std::vector<ON_3dVector>& ups, const std::vector<ON_2dPoint>& profile, bool closed,
           const std::vector<double>& scale)
{
    const int n = line.Count();
    const int k = int(profile.size());
    if (n < 2 || k < 3) return;
    const int base = out.m_V.Count();
    ON_3dVector prevUp = ON_3dVector::ZeroVector;
    for (int i = 0; i < n; ++i) {
        ON_3dVector t;
        if (closed) t = line[(i + 1) % n] - line[(i - 1 + n) % n];
        else t = i == 0 ? line[1] - line[0] : i == n - 1 ? line[n - 1] - line[n - 2] : line[i + 1] - line[i - 1];
        if (!t.Unitize()) t = ON_3dVector::XAxis;
        ON_3dVector up = i < int(ups.size()) ? ups[size_t(i)] : prevUp;
        if (up.IsZero()) up = anyPerpendicular(t);
        up = up - (up * t) * t;
        if (!up.Unitize()) up = anyPerpendicular(t);
        prevUp = up;
        ON_3dVector across = ON_CrossProduct(t, up);
        across.Unitize();
        const double s = i < int(scale.size()) ? scale[size_t(i)] : 1.0;
        for (const ON_2dPoint& q : profile) out.m_V.Append(ON_3fPoint(line[i] + s * q.x * across + s * q.y * up));
    }
    const int rings = closed ? n : n - 1;
    for (int i = 0; i < rings; ++i)
        for (int j = 0; j < k; ++j) {
            const int i2 = (i + 1) % n;
            const int a = base + i * k + j, b = base + i * k + (j + 1) % k, c = base + i2 * k + (j + 1) % k, d = base + i2 * k + j;
            out.SetQuad(out.m_F.Count(), a, b, c, d);
        }
    if (!closed)
        for (int end = 0; end < 2; ++end) {
            const int first = base + (end == 0 ? 0 : (n - 1) * k);
            ON_3dPoint mid(0, 0, 0);
            for (int j = 0; j < k; ++j) mid += ON_3dPoint(out.m_V[first + j]);
            const int c = out.m_V.Count();
            out.m_V.Append(ON_3fPoint(mid / double(k)));
            for (int j = 0; j < k; ++j) {
                const int a = first + j, b = first + (j + 1) % k;
                if (end == 0) out.SetTriangle(out.m_F.Count(), c, b, a);
                else out.SetTriangle(out.m_F.Count(), c, a, b);
            }
        }
}

// ---------------------------------------------------------------- Butterfly

namespace {

struct TriTopo {
    const PolyMesh& m;
    std::unordered_map<long long, std::vector<int>> edgeTris;
    std::vector<std::vector<int>> pointTris;
    explicit TriTopo(const PolyMesh& pm) : m(pm), pointTris(pm.v.size())
    {
        for (size_t t = 0; t < pm.f.size(); ++t) {
            const auto& f = pm.f[t];
            for (int i = 0; i < 3; ++i) {
                edgeTris[edgeKey(f[size_t(i)], f[size_t((i + 1) % 3)])].push_back(int(t));
                pointTris[size_t(f[size_t(i)])].push_back(int(t));
            }
        }
    }
    int third(int t, int a, int b) const
    {
        for (int x : m.f[size_t(t)])
            if (x != a && x != b) return x;
        return -1;
    }
    const std::vector<int>* trisOf(int a, int b) const
    {
        const auto it = edgeTris.find(edgeKey(a, b));
        return it == edgeTris.end() ? nullptr : &it->second;
    }
    bool interior(int v) const
    {
        for (int t : pointTris[size_t(v)])
            for (int x : m.f[size_t(t)]) {
                if (x == v) continue;
                const auto* ts = trisOf(v, x);
                if (!ts || ts->size() != 2) return false;
            }
        return !pointTris[size_t(v)].empty();
    }
    // The neighbours of an inner point in order round it, starting at `start`. Empty when it does not close.
    std::vector<int> ring(int v, int start) const
    {
        std::vector<int> r{start};
        int cur = start, prev = -1;
        for (size_t guard = 0; guard < 64; ++guard) {
            const auto* ts = trisOf(v, cur);
            if (!ts || ts->size() != 2) return {};
            const int t = (*ts)[0] != prev ? (*ts)[0] : (*ts)[1];
            const int y = third(t, v, cur);
            if (y == start) return r;
            r.push_back(y);
            prev = t;
            cur = y;
        }
        return {};
    }
    // The other neighbour of a border point along the border (not `not_`), -1 if none.
    int borderNeighbour(int v, int not_) const
    {
        for (int t : pointTris[size_t(v)])
            for (int x : m.f[size_t(t)]) {
                if (x == v || x == not_) continue;
                const auto* ts = trisOf(v, x);
                if (ts && ts->size() == 1) return x;
            }
        return -1;
    }
};

// Zorin's stencil round an inner point v of valence k: 3/4 v + sum s_j ring_j.
ON_3dPoint kStencil(const PolyMesh& m, int v, const std::vector<int>& ring)
{
    const int k = int(ring.size());
    ON_3dPoint p = 0.75 * m.v[size_t(v)];
    for (int j = 0; j < k; ++j) {
        double s;
        if (k == 3) s = j == 0 ? 5.0 / 12 : -1.0 / 12;
        else if (k == 4) s = j == 0 ? 3.0 / 8 : j == 2 ? -1.0 / 8 : 0;
        else s = (0.25 + std::cos(2 * ON_PI * j / k) + 0.5 * std::cos(4 * ON_PI * j / k)) / k;
        p += s * ON_3dVector(m.v[size_t(ring[size_t(j)])]);
    }
    return p;
}

PolyMesh butterflyOnce(const PolyMesh& m)
{
    TriTopo topo(m);
    PolyMesh out;
    out.v = m.v;
    std::vector<char> inner(m.v.size());
    for (size_t i = 0; i < m.v.size(); ++i) inner[i] = topo.interior(int(i));
    std::unordered_map<long long, int> mid;
    auto edgePoint = [&](int a, int b) -> int {
        const long long key = edgeKey(a, b);
        const auto it = mid.find(key);
        if (it != mid.end()) return it->second;
        const ON_3dPoint A = m.v[size_t(a)], B = m.v[size_t(b)];
        ON_3dPoint P = 0.5 * (A + B);
        const auto* ts = topo.trisOf(a, b);
        if (ts && ts->size() == 1) {
            const int a2 = topo.borderNeighbour(a, b), b2 = topo.borderNeighbour(b, a);
            if (a2 >= 0 && b2 >= 0) P = (9.0 / 16) * (A + B) - (1.0 / 16) * (m.v[size_t(a2)] + ON_3dVector(m.v[size_t(b2)]));
        } else if (ts && ts->size() == 2) {
            const std::vector<int> ra = inner[size_t(a)] ? topo.ring(a, b) : std::vector<int>{};
            const std::vector<int> rb = inner[size_t(b)] ? topo.ring(b, a) : std::vector<int>{};
            if (ra.size() == 6 && rb.size() == 6) {
                P = 0.5 * (A + B) + 0.125 * (ON_3dVector(m.v[size_t(ra[1])]) + ON_3dVector(m.v[size_t(ra[5])])) -
                    0.0625 * (ON_3dVector(m.v[size_t(ra[2])]) + ON_3dVector(m.v[size_t(ra[4])]) + ON_3dVector(m.v[size_t(rb[2])]) +
                              ON_3dVector(m.v[size_t(rb[4])]));
            } else if (ra.size() >= 3 && rb.size() >= 3) {
                if (ra.size() != 6 && rb.size() != 6) P = 0.5 * (kStencil(m, a, ra) + kStencil(m, b, rb));
                else P = ra.size() != 6 ? kStencil(m, a, ra) : kStencil(m, b, rb);
            } else if (ra.size() >= 3) {
                P = kStencil(m, a, ra);
            } else if (rb.size() >= 3) {
                P = kStencil(m, b, rb);
            } else {
                const int c = topo.third((*ts)[0], a, b), d = topo.third((*ts)[1], a, b);
                P = 0.375 * (A + B) + 0.125 * (m.v[size_t(c)] + ON_3dVector(m.v[size_t(d)]));
            }
        }
        out.v.push_back(P);
        mid[key] = int(out.v.size()) - 1;
        return int(out.v.size()) - 1;
    };
    for (size_t t = 0; t < m.f.size(); ++t) {
        const int a = m.f[t][0], b = m.f[t][1], c = m.f[t][2];
        const int ab = edgePoint(a, b), bc = edgePoint(b, c), ca = edgePoint(c, a);
        const int par = t < m.parent.size() ? m.parent[t] : int(t);
        for (const auto& f : {std::vector<int>{a, ab, ca}, std::vector<int>{ab, b, bc}, std::vector<int>{ca, bc, c}, std::vector<int>{ab, bc, ca}}) {
            out.f.push_back(f);
            out.parent.push_back(par);
        }
    }
    return out;
}

}  // namespace

PolyMesh butterfly(const PolyMesh& pm, int levels)
{
    PolyMesh m = trianglesOf(pm);
    if (m.parent.size() != m.f.size()) m.resetParents();
    for (int i = 0; i < levels; ++i) m = butterflyOnce(m);
    return m;
}

// ---------------------------------------------------------------- crystals

PolyMesh crystallise(const PolyMesh& pm, const std::vector<double>& heights, const CrystalOptions& o, int* bare)
{
    PolyMesh out;
    out.v = pm.v;
    Rand r(o.seed);
    const double rnd = std::clamp(o.randomness, 0.0, 1.0);
    int bareCount = 0;
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& face = pm.f[f];
        const int n = int(face.size());
        const int par = f < pm.parent.size() ? pm.parent[f] : int(f);
        const ON_3dVector N = faceNormalOf(pm, int(f));
        const double u1 = r.uniform(), u2 = r.uniform(), u3 = r.uniform(), u4 = r.uniform(), u5 = r.uniform();
        double h = perItem(heights, f);
        if (u1 < 0.35 * rnd || N.IsZero() || std::fabs(h) < ON_ZERO_TOLERANCE) {
            out.f.push_back(face);
            out.parent.push_back(par);
            ++bareCount;
            continue;
        }
        h *= 1 + rnd * (2 * u2 - 1);
        if (std::fabs(h) < 0.05 * std::fabs(perItem(heights, f))) h = 0.05 * perItem(heights, f);
        const ON_3dPoint C = faceCentre(pm, int(f));
        const double size = std::sqrt(std::max(faceAreaOf(pm, int(f)), 0.0));
        const double inset = std::clamp(o.inset, 0.0, 0.95);
        const double taper = std::clamp(1.0 - 0.12 - 0.25 * rnd * u3, 0.3, 1.0);
        std::vector<int> foot(static_cast<size_t>(n)), top(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint c = pm.v[size_t(face[size_t(i)])];
            if (inset <= 1e-9) {
                foot[size_t(i)] = face[size_t(i)];
                continue;
            }
            out.v.push_back(c + inset * (C - c));
            foot[size_t(i)] = int(out.v.size()) - 1;
        }
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint fp = out.v[size_t(foot[size_t(i)])];
            out.v.push_back(C + taper * (fp - C) + h * N);
            top[size_t(i)] = int(out.v.size()) - 1;
        }
        const ON_3dVector lean = turned(anyPerpendicular(N), N, 2 * ON_PI * u4) * (0.35 * rnd * size * u5);
        out.v.push_back(C + N * (h * (1 + std::max(0.0, o.tip))) + lean);
        const int tip = int(out.v.size()) - 1;
        auto add = [&](std::vector<int> q) {
            out.f.push_back(std::move(q));
            out.parent.push_back(par);
        };
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            if (inset > 1e-9) add({face[size_t(i)], face[size_t(j)], foot[size_t(j)], foot[size_t(i)]});
            add({foot[size_t(i)], foot[size_t(j)], top[size_t(j)], top[size_t(i)]});
            if (o.tip > 1e-9) add({top[size_t(i)], top[size_t(j)], tip});
        }
        if (o.tip <= 1e-9) add(top);
    }
    if (bare) *bare = bareCount;
    out.compact();
    return out;
}

// ---------------------------------------------------------------- facets

PolyMesh facet(const PolyMesh& pm, double size, double depth, long long seed, int* seeds, int* levels)
{
    PolyMesh m = trianglesOf(pm);
    if (m.parent.size() != m.f.size()) m.resetParents();
    const int lv = refineTo(m, size / 4, 1.5e6);
    if (levels) *levels = lv;
    const std::vector<ON_3dVector> n = pointNormals(m);
    const std::vector<int> s = spreadPoints(m, size, seed);
    if (seeds) *seeds = int(s.size());
    PointHash h(size);
    for (size_t i = 0; i < s.size(); ++i) h.add(m.v[size_t(s[i])], int(i));
    std::vector<ON_3dPoint> moved = m.v;
    for (size_t i = 0; i < m.v.size(); ++i) {
        const ON_3dPoint p = m.v[i];
        double best = ON_DBL_MAX, bestT = 0;
        h.near(p, 2, [&](int k) {
            const int q = s[size_t(k)];
            const ON_3dVector mN = n[size_t(q)];
            const double d = n[i] * mN;
            if (d < 0.35) return;
            if (p.DistanceTo(m.v[size_t(q)]) > 2.5 * size) return;
            const double t = ((m.v[size_t(q)] - p) * mN) / d;
            if (std::fabs(t) < best) best = std::fabs(t), bestT = t;
        });
        if (best < ON_DBL_MAX) moved[i] = p + std::clamp(depth, 0.0, 1.0) * bestT * n[i];
    }
    m.v = moved;
    return m;
}

// ---------------------------------------------------------------- hair

std::vector<ON_Polyline> hair(const PolyMesh& pm, const HairOptions& o)
{
    std::vector<ON_Polyline> out;
    const PolyMesh t = trianglesOf(pm);
    if (t.f.empty() || o.count <= 0) return out;
    const std::vector<ON_3dVector> pn = pointNormals(t);
    std::vector<double> cum;
    double total = 0;
    for (size_t f = 0; f < t.f.size(); ++f) {
        total += std::max(0.0, faceAreaOf(t, int(f)));
        cum.push_back(total);
    }
    if (!(total > 0)) return out;
    Rand r(o.seed);
    const int segs = std::clamp(o.segments, 1, 64);
    const ON_3dVector down(0, 0, -1);
    const double rnd = std::clamp(o.randomness, 0.0, 1.0);
    for (int s = 0; s < o.count; ++s) {
        const double pick = r.uniform() * total;
        const size_t f = size_t(std::lower_bound(cum.begin(), cum.end(), pick) - cum.begin());
        const auto& face = t.f[std::min(f, t.f.size() - 1)];
        double a = r.uniform(), b = r.uniform();
        if (a + b > 1) a = 1 - a, b = 1 - b;
        const ON_3dPoint P = t.v[size_t(face[0])] + a * (t.v[size_t(face[1])] - t.v[size_t(face[0])]) + b * (t.v[size_t(face[2])] - t.v[size_t(face[0])]);
        ON_3dVector N = unit((1 - a - b) * pn[size_t(face[0])] + a * pn[size_t(face[1])] + b * pn[size_t(face[2])]);
        if (N.IsZero()) N = ON_3dVector::ZAxis;
        const double L = o.length * (1 + rnd * (r.uniform() - 0.5));
        const double step = L / segs;
        // A slight lean (no strand stands dead straight; gravity needs it to bend one way), more with randomness.
        ON_3dVector d = unit(N + anyPerpendicular(N) * (0.1 + 0.4 * rnd * r.uniform()));
        d = unit(turned(d, N, 2 * ON_PI * r.uniform()));
        ON_Polyline line;
        ON_3dPoint q = P;
        line.Append(q);
        for (int k = 0; k < segs; ++k) {
            d = unit(d + down * (std::clamp(o.gravity, 0.0, 2.0) * 8.0 / segs));
            if (std::fabs(o.curl) > 1e-12) d = unit(turned(d, N, 2 * ON_PI * o.curl / segs));
            if (d.IsZero()) d = N;
            q += d * step;
            line.Append(q);
        }
        out.push_back(std::move(line));
    }
    return out;
}

// ---------------------------------------------------------------- pores

PolyMesh pores(const PolyMesh& pm, double radius, double depth, double spacing, long long seed, int* count, int* levels)
{
    PolyMesh m = trianglesOf(pm);
    if (m.parent.size() != m.f.size()) m.resetParents();
    const int lv = refineTo(m, radius / 2.5, 1.5e6);
    if (levels) *levels = lv;
    const std::vector<ON_3dVector> n = pointNormals(m);
    const std::vector<int> s = spreadPoints(m, std::max(spacing, radius * 1e-3), seed);
    if (count) *count = int(s.size());
    PointHash h(radius);
    for (size_t i = 0; i < s.size(); ++i) h.add(m.v[size_t(s[i])], s[i]);
    std::vector<ON_3dPoint> moved = m.v;
    for (size_t i = 0; i < m.v.size(); ++i) {
        double most = 0;
        h.near(m.v[i], 1, [&](int q) {
            const double d = m.v[i].DistanceTo(m.v[size_t(q)]) / radius;
            if (d >= 1) return;
            const double w = (1 - d * d) * (1 - d * d);
            most = std::max(most, w);
        });
        moved[i] = m.v[i] - depth * most * n[i];
    }
    m.v = moved;
    return m;
}

// ---------------------------------------------------------------- weaving

namespace {

void weaveContinuous(const PolyMesh& pm, const WeaveOptions& o, WeaveResult& r)
{
    const PolyEdges E = polyEdges(pm);
    const size_t F = pm.f.size();
    // Chequerboard colours across edges (quads only).
    std::vector<int> colour(F, -1);
    for (size_t s = 0; s < F; ++s) {
        if (colour[s] >= 0 || pm.f[s].size() != 4) continue;
        colour[s] = 0;
        std::queue<int> q;
        q.push(int(s));
        while (!q.empty()) {
            const int f = q.front();
            q.pop();
            for (int e : E.faceEdge[size_t(f)])
                for (int g : E.faces[size_t(e)]) {
                    if (g == f || pm.f[size_t(g)].size() != 4) continue;
                    if (colour[size_t(g)] < 0) {
                        colour[size_t(g)] = 1 - colour[size_t(f)];
                        q.push(g);
                    } else if (colour[size_t(g)] == colour[size_t(f)] && g > f) {
                        ++r.clashes;
                    }
                }
        }
    }
    const double me = meanEdge(pm);
    const double width = o.width > 0 ? o.width : 0.42 * me;
    const double thick = o.thickness > 0 ? o.thickness : width / 5;
    const double lift = o.lift > 0 ? o.lift : 0.8 * thick;
    std::vector<ON_3dVector> fn(F);
    std::vector<ON_3dPoint> fc(F);
    for (size_t f = 0; f < F; ++f) fn[f] = faceNormalOf(pm, int(f)), fc[f] = faceCentre(pm, int(f));
    auto edgeMid = [&](int e) { return 0.5 * (pm.v[size_t(E.ends[size_t(e)].first)] + pm.v[size_t(E.ends[size_t(e)].second)]); };
    auto edgeNormal = [&](int e) {
        ON_3dVector n = ON_3dVector::ZeroVector;
        for (int g : E.faces[size_t(e)]) n += fn[size_t(g)];
        return unit(n);
    };
    std::vector<std::array<char, 2>> used(F, {0, 0});
    // Walk from face f through its edge at corner `k` (the strand leaves there): the faces and the corner each enters at.
    auto walk = [&](int f, int k, std::vector<std::pair<int, int>>& steps, bool& loop, bool& stoppedAtOther) {
        loop = false;
        stoppedAtOther = false;
        const int startFace = f, startPair = k % 2;
        int cur = f, out = k;
        for (size_t guard = 0; guard < 4 * F + 8; ++guard) {
            const int e = E.faceEdge[size_t(cur)][size_t(out)];
            int g = -1;
            for (int x : E.faces[size_t(e)])
                if (x != cur) g = x;
            if (E.faces[size_t(e)].size() != 2 || g < 0) return e;
            if (pm.f[size_t(g)].size() != 4) {
                stoppedAtOther = true;
                return e;
            }
            int in = 0;
            for (int i = 0; i < 4; ++i)
                if (E.faceEdge[size_t(g)][size_t(i)] == e) in = i;
            if (g == startFace && in % 2 == startPair) {
                loop = true;
                return e;
            }
            if (used[size_t(g)][size_t(in % 2)]) return e;
            steps.push_back({g, in});
            cur = g;
            out = (in + 2) % 4;
        }
        return -1;
    };
    for (size_t f0 = 0; f0 < F; ++f0) {
        if (pm.f[f0].size() != 4) continue;
        for (int pair = 0; pair < 2; ++pair) {
            if (used[f0][size_t(pair)]) continue;
            used[f0][size_t(pair)] = 1;
            std::vector<std::pair<int, int>> fwd, back;
            bool loop = false, other1 = false, other2 = false;
            const int endF = walk(int(f0), pair + 2, fwd, loop, other1);
            for (const auto& s : fwd) used[size_t(s.first)][size_t(s.second % 2)] = 1;
            int endB = -1;
            if (!loop) {
                bool loop2 = false;
                endB = walk(int(f0), pair, back, loop2, other2);
                for (const auto& s : back) used[size_t(s.first)][size_t(s.second % 2)] = 1;
            }
            if (other1 || other2) ++r.stopped;
            // The faces in order, each with the corner the strand enters by.
            std::vector<std::pair<int, int>> seq;
            for (auto it = back.rbegin(); it != back.rend(); ++it) seq.push_back({it->first, (it->second + 2) % 4});
            seq.push_back({int(f0), pair});
            for (const auto& s : fwd) seq.push_back(s);
            ON_Polyline line;
            std::vector<ON_3dVector> ups;
            auto addPoint = [&](const ON_3dPoint& p, const ON_3dVector& n) {
                line.Append(p);
                ups.push_back(n);
            };
            if (!loop && endB >= 0) addPoint(edgeMid(endB), edgeNormal(endB));
            for (size_t i = 0; i < seq.size(); ++i) {
                const auto [g, in] = seq[i];
                const int eIn = E.faceEdge[size_t(g)][size_t(in)];
                if (i > 0 || loop) addPoint(edgeMid(eIn), edgeNormal(eIn));
                const int c = colour[size_t(g)] < 0 ? 0 : colour[size_t(g)];
                const double sign = (c == 0 ? 1.0 : -1.0) * (in % 2 == 0 ? 1.0 : -1.0);
                addPoint(fc[size_t(g)] + fn[size_t(g)] * (sign * lift), fn[size_t(g)]);
            }
            if (!loop && endF >= 0) addPoint(edgeMid(endF), edgeNormal(endF));
            if (line.Count() < 2) continue;
            const int per = 4;
            ON_Polyline smooth = line.Count() >= 3 ? smoothPolyline(line, per, loop) : line;
            ON_Polyline upLine;
            for (const auto& u : ups) upLine.Append(ON_3dPoint(u));
            const ON_Polyline upSmooth = line.Count() >= 3 ? smoothPolyline(upLine, per, loop) : upLine;
            std::vector<ON_3dVector> su;
            for (int i = 0; i < upSmooth.Count(); ++i) su.push_back(unit(ON_3dVector(upSmooth[i])));
            sweep(r.solid, smooth, su, ribbonProfile(width, thick), loop);
            r.strands.push_back(smooth);
            r.closed.push_back(loop);
            r.family.push_back(pair);
        }
    }
}

void weaveChain(const PolyMesh& pm, const WeaveOptions& o, WeaveResult& r)
{
    const PolyEdges E = polyEdges(pm);
    const size_t F = pm.f.size();
    const double me = meanEdge(pm);
    const double wire = (o.width > 0 ? o.width : 0.12 * me) / 2;
    std::vector<double> R(F);
    std::vector<ON_3dPoint> C(F);
    std::vector<ON_3dVector> N(F);
    for (size_t f = 0; f < F; ++f) {
        C[f] = faceCentre(pm, int(f));
        N[f] = faceNormalOf(pm, int(f));
        double least = ON_DBL_MAX;
        for (int e : E.faceEdge[f]) {
            const ON_3dPoint m = 0.5 * (pm.v[size_t(E.ends[size_t(e)].first)] + pm.v[size_t(E.ends[size_t(e)].second)]);
            least = std::min(least, C[f].DistanceTo(m));
        }
        R[f] = 0.55 * least;
    }
    const auto prof = roundProfile(wire, 6);
    const int segs = 16;  // chain mail has many rings: light enough to show (a ring 96 quads)
    for (size_t f = 0; f < F; ++f) {
        if (N[f].IsZero() || !(R[f] > 2 * wire)) continue;
        const ON_3dVector x = anyPerpendicular(N[f]), y = ON_CrossProduct(N[f], x);
        ON_Polyline ring;
        for (int i = 0; i < segs; ++i) ring.Append(C[f] + R[f] * (std::cos(2 * ON_PI * i / segs) * x + std::sin(2 * ON_PI * i / segs) * y));
        sweep(r.solid, ring, std::vector<ON_3dVector>(size_t(segs), N[f]), prof, true);
        ON_Polyline shown = ring;
        shown.Append(ring[0]);
        r.strands.push_back(shown);
        r.closed.push_back(true);
        r.family.push_back(2);
    }
    for (size_t e = 0; e < E.ends.size(); ++e) {
        if (E.faces[e].size() != 2) continue;
        const int f = E.faces[e][0], g = E.faces[e][1];
        ON_3dVector u = C[size_t(g)] - C[size_t(f)];
        const double L = u.Length();
        if (!u.Unitize() || !(R[size_t(f)] > 2 * wire) || !(R[size_t(g)] > 2 * wire)) continue;
        ON_3dVector up = unit(N[size_t(f)] + N[size_t(g)]);
        up = unit(up - (up * u) * u);
        if (up.IsZero()) continue;
        const double Rm = 0.5 * (R[size_t(f)] + R[size_t(g)]);
        const double a = L / 2 - 0.45 * Rm, b = 0.6 * Rm + 2.5 * wire;
        if (!(a > 2 * wire)) continue;
        const ON_3dPoint M = 0.5 * (C[size_t(f)] + C[size_t(g)]);
        ON_Polyline ring;
        std::vector<ON_3dVector> ups;
        const ON_3dVector side = ON_CrossProduct(u, up);
        for (int i = 0; i < segs; ++i) {
            const double t = 2 * ON_PI * i / segs;
            ring.Append(M + a * std::cos(t) * u + b * std::sin(t) * up);
            ups.push_back(side);
        }
        sweep(r.solid, ring, ups, prof, true);
        ON_Polyline shown = ring;
        shown.Append(ring[0]);
        r.strands.push_back(shown);
        r.closed.push_back(true);
        r.family.push_back(3);
    }
}

void weaveThatch(const PolyMesh& pm, const WeaveOptions& o, WeaveResult& r)
{
    const PolyMesh t = trianglesOf(pm);
    double area = 0;
    for (size_t f = 0; f < pm.f.size(); ++f) area += std::max(0.0, faceAreaOf(pm, int(f)));
    const double faceSize = pm.f.empty() ? 1 : std::sqrt(area / double(pm.f.size()));
    const double L = o.length > 0 ? o.length : 2 * faceSize;
    const double thick = o.width > 0 ? o.width : L / 45;
    Rand rnd(o.seed);
    const int per = std::clamp(o.straws, 1, 400);
    const auto prof = roundProfile(thick / 2, 5);
    ON_3dVector down = unit(o.down);
    if (down.IsZero()) down = ON_3dVector(0, 0, -1);
    for (size_t f = 0; f < pm.f.size(); ++f) {
        const auto& face = pm.f[f];
        const ON_3dVector N = faceNormalOf(pm, int(f));
        if (N.IsZero()) continue;
        ON_3dVector d = down - (down * N) * N;
        if (!d.Unitize()) d = anyPerpendicular(N);
        const ON_3dPoint C = faceCentre(pm, int(f));
        for (int s = 0; s < per; ++s) {
            // A random place in the face: a random corner's triangle with the centre.
            const size_t i = size_t(rnd.next() % face.size());
            const ON_3dPoint A = pm.v[size_t(face[i])], B = pm.v[size_t(face[(i + 1) % face.size()])];
            double a = rnd.uniform(), b = rnd.uniform();
            if (a + b > 1) a = 1 - a, b = 1 - b;
            const ON_3dPoint P = C + a * (A - C) + b * (B - C);
            const ON_3dVector dir = unit(turned(d, N, 0.18 * (rnd.uniform() - 0.5)));
            const double len = L * (0.8 + 0.4 * rnd.uniform());
            const ON_3dPoint start = P - dir * (0.15 * len) + N * (0.5 * thick);
            const ON_3dPoint end = P + dir * (0.85 * len) + N * (0.12 * len + thick * (1 + rnd.uniform()));
            ON_Polyline line;
            line.Append(start);
            line.Append(0.5 * (start + end) + N * (0.02 * len));
            line.Append(end);
            sweep(r.solid, line, {N, N, N}, prof, false);
            r.strands.push_back(line);
            r.closed.push_back(false);
            r.family.push_back(0);
        }
    }
    (void)t;
}

}  // namespace

WeaveResult weave(const PolyMesh& pm, const WeaveOptions& o)
{
    WeaveResult r;
    if (o.style == WeaveStyle::Continuous) weaveContinuous(pm, o, r);
    else if (o.style == WeaveStyle::Chain) weaveChain(pm, o, r);
    else weaveThatch(pm, o, r);
    if (r.solid.m_F.Count()) {
        r.solid.ComputeFaceNormals();
        r.solid.ComputeVertexNormals();
    }
    return r;
}

// ---------------------------------------------------------------- unfolding

namespace {

double cross2(const ON_2dPoint& o, const ON_2dPoint& a, const ON_2dPoint& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); }

bool segmentsCross(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& c, const ON_2dPoint& d)
{
    const double d1 = cross2(c, d, a), d2 = cross2(c, d, b), d3 = cross2(a, b, c), d4 = cross2(a, b, d);
    return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) && ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}

bool insidePolygon(const std::vector<ON_2dPoint>& p, const ON_2dPoint& q)
{
    bool in = false;
    for (size_t i = 0, j = p.size() - 1; i < p.size(); j = i++)
        if (((p[i].y > q.y) != (p[j].y > q.y)) && q.x < (p[j].x - p[i].x) * (q.y - p[i].y) / (p[j].y - p[i].y) + p[i].x) in = !in;
    return in;
}

std::vector<ON_2dPoint> shrunk(const std::vector<ON_2dPoint>& p, double by)
{
    ON_2dPoint c(0, 0);
    for (const auto& q : p) c += q;
    c = c / double(p.size());
    std::vector<ON_2dPoint> out;
    for (const auto& q : p) out.push_back(q + by * (c - q));
    return out;
}

bool polygonsOverlap(const std::vector<ON_2dPoint>& a0, const std::vector<ON_2dPoint>& b0)
{
    const auto a = shrunk(a0, 1e-4), b = shrunk(b0, 1e-4);
    for (size_t i = 0; i < a.size(); ++i)
        for (size_t j = 0; j < b.size(); ++j)
            if (segmentsCross(a[i], a[(i + 1) % a.size()], b[j], b[(j + 1) % b.size()])) return true;
    ON_2dPoint ca(0, 0), cb(0, 0);
    for (const auto& q : a) ca += q;
    for (const auto& q : b) cb += q;
    ca = ca / double(a.size()), cb = cb / double(b.size());
    return insidePolygon(b, ca) || insidePolygon(a, cb);
}

// A rigid motion of the plane (turn then move).
struct Motion2 {
    double c = 1, s = 0;
    ON_2dVector t = ON_2dVector(0, 0);
    ON_2dPoint operator()(const ON_2dPoint& p) const { return ON_2dPoint(c * p.x - s * p.y + t.x, s * p.x + c * p.y + t.y); }
};

// The motion taking a -> A and b -> B (lengths alike).
Motion2 motionOf(const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& A, const ON_2dPoint& B)
{
    const double ang = std::atan2(B.y - A.y, B.x - A.x) - std::atan2(b.y - a.y, b.x - a.x);
    Motion2 m;
    m.c = std::cos(ang), m.s = std::sin(ang);
    const ON_2dPoint ra(m.c * a.x - m.s * a.y, m.s * a.x + m.c * a.y);
    m.t = A - ra;
    return m;
}

struct PointKeys {
    double tol;
    std::vector<ON_2dPoint> pts;
    std::unordered_map<long long, std::vector<int>> cells;
    explicit PointKeys(double t) : tol(t > 0 ? t : 1e-9) {}
    long long key(long long i, long long j) const { return (i << 32) ^ (j & 0xFFFFFFFF); }
    int id(const ON_2dPoint& p)
    {
        const long long i = (long long)std::floor(p.x / tol), j = (long long)std::floor(p.y / tol);
        for (long long a = -1; a <= 1; ++a)
            for (long long b = -1; b <= 1; ++b) {
                const auto it = cells.find(key(i + a, j + b));
                if (it == cells.end()) continue;
                for (int k : it->second)
                    if (pts[size_t(k)].DistanceTo(p) <= tol) return k;
            }
        pts.push_back(p);
        cells[key(i, j)].push_back(int(pts.size()) - 1);
        return int(pts.size()) - 1;
    }
};

// Directed segments (the piece on their left) chained into loops, each segment leaving where the last one ended: the outer
// loop runs anticlockwise, holes clockwise, so their signed areas add up to the piece's.
std::vector<ON_Polyline> chain(const std::vector<std::pair<ON_2dPoint, ON_2dPoint>>& segs, double tol)
{
    PointKeys keys(tol);
    std::vector<std::pair<int, int>> s;
    for (const auto& [a, b] : segs) {
        const int i = keys.id(a), j = keys.id(b);
        if (i != j) s.push_back({i, j});
    }
    std::unordered_map<int, std::vector<int>> at;
    for (size_t k = 0; k < s.size(); ++k) at[s[k].first].push_back(int(k));
    std::vector<char> used(s.size(), 0);
    std::vector<ON_Polyline> loops;
    for (size_t k0 = 0; k0 < s.size(); ++k0) {
        if (used[k0]) continue;
        used[k0] = 1;
        ON_Polyline p;
        const int first = s[k0].first;
        int cur = s[k0].second;
        p.Append(ON_3dPoint(keys.pts[size_t(first)].x, keys.pts[size_t(first)].y, 0));
        p.Append(ON_3dPoint(keys.pts[size_t(cur)].x, keys.pts[size_t(cur)].y, 0));
        for (size_t guard = 0; guard < s.size() && cur != first; ++guard) {
            int next = -1;
            for (int k : at[cur])
                if (!used[size_t(k)]) {
                    next = k;
                    break;
                }
            if (next < 0) break;
            used[size_t(next)] = 1;
            cur = s[size_t(next)].second;
            p.Append(ON_3dPoint(keys.pts[size_t(cur)].x, keys.pts[size_t(cur)].y, 0));
        }
        loops.push_back(std::move(p));
    }
    std::sort(loops.begin(), loops.end(), [](const ON_Polyline& a, const ON_Polyline& b) {
        auto area = [](const ON_Polyline& p) {
            double s = 0;
            for (int i = 0; i + 1 < p.Count(); ++i) s += p[i].x * p[i + 1].y - p[i + 1].x * p[i].y;
            return std::fabs(s);
        };
        return area(a) > area(b);
    });
    return loops;
}

}  // namespace

UnfoldResult unfold(const PolyMesh& input, const UnfoldOptions& o)
{
    UnfoldResult res;
    // Faces not flat are cut into triangles (a face must lie flat as it is).
    PolyMesh pm = input;
    if (pm.parent.size() != pm.f.size()) pm.resetParents();
    {
        const double me = meanEdge(pm);
        bool bent = false;
        for (size_t f = 0; f < pm.f.size() && !bent; ++f) {
            if (pm.f[f].size() <= 3) continue;
            std::vector<ON_3dPoint> p;
            for (int i : pm.f[f]) p.push_back(pm.v[size_t(i)]);
            const ON_Plane pl = bestPlane(p);
            for (const auto& q : p) bent = bent || std::fabs(pl.DistanceTo(q)) > 1e-6 * me;
        }
        if (bent) pm = triangulatePoly(pm);
    }
    const size_t F = pm.f.size();
    if (!F) {
        res.why = "The mesh has no faces.";
        return res;
    }
    const PolyEdges E = polyEdges(pm);
    const double me = meanEdge(pm);
    std::vector<ON_3dVector> N(F);
    std::vector<std::vector<ON_2dPoint>> local(F);
    for (size_t f = 0; f < F; ++f) {
        N[f] = faceNormalOf(pm, int(f));
        const auto& face = pm.f[f];
        const ON_3dPoint o0 = pm.v[size_t(face[0])];
        ON_3dVector x = pm.v[size_t(face[1])] - o0;
        x = x - (x * N[f]) * N[f];
        x.Unitize();
        const ON_3dVector y = ON_CrossProduct(N[f], x);
        for (int i : face) {
            const ON_3dVector d = pm.v[size_t(i)] - o0;
            local[f].push_back(ON_2dPoint(d * x, d * y));
        }
    }
    auto dihedral = [&](int e) -> double {
        if (E.faces[size_t(e)].size() != 2) return 180;
        const double c = std::clamp(N[size_t(E.faces[size_t(e)][0])] * N[size_t(E.faces[size_t(e)][1])], -1.0, 1.0);
        return std::acos(c) * 180 / ON_PI;
    };
    auto weightOf = [&](int f) { return o.weights.empty() ? 0.0 : perItem(o.weights, size_t(pm.parent[size_t(f)])); };
    auto cost = [&](int e) {
        double c = dihedral(e);
        if (E.faces[size_t(e)].size() == 2) c += o.weightScale * std::fabs(weightOf(E.faces[size_t(e)][0]) - weightOf(E.faces[size_t(e)][1]));
        return c;
    };
    // The flattest faces first.
    std::vector<int> order(F);
    std::vector<double> rough(F, 0);
    for (size_t f = 0; f < F; ++f) {
        order[f] = int(f);
        for (int e : E.faceEdge[f]) rough[f] += cost(e);
        rough[f] /= double(E.faceEdge[f].size());
    }
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return rough[size_t(a)] < rough[size_t(b)]; });
    std::vector<int> piece(F, -1);
    std::vector<std::vector<ON_2dPoint>> flat(F);
    std::vector<char> tree(E.ends.size(), 0);
    const double cell = std::max(me, 1e-9);
    struct Piece {
        std::vector<int> faces;
        std::unordered_map<long long, std::vector<int>> grid;
    };
    std::vector<Piece> pieces;
    auto cellsOf = [&](const std::vector<ON_2dPoint>& p, std::vector<long long>& keys) {
        double x0 = ON_DBL_MAX, y0 = ON_DBL_MAX, x1 = -ON_DBL_MAX, y1 = -ON_DBL_MAX;
        for (const auto& q : p) x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
        keys.clear();
        for (long long i = (long long)std::floor(x0 / cell); i <= (long long)std::floor(x1 / cell); ++i)
            for (long long j = (long long)std::floor(y0 / cell); j <= (long long)std::floor(y1 / cell); ++j) keys.push_back((i << 32) ^ (j & 0xFFFFFFFF));
    };
    std::vector<long long> keys;
    const double maxAngle = std::clamp(o.maxAngle, 0.0, 180.0);
    for (int seed : order) {
        if (piece[size_t(seed)] >= 0) continue;
        const int P = int(pieces.size());
        pieces.push_back({});
        Piece& pc = pieces.back();
        auto place = [&](int f, const std::vector<ON_2dPoint>& pts) {
            piece[size_t(f)] = P;
            flat[size_t(f)] = pts;
            pc.faces.push_back(f);
            cellsOf(pts, keys);
            for (long long k : keys) pc.grid[k].push_back(f);
        };
        place(seed, local[size_t(seed)]);
        using Item = std::pair<double, std::pair<int, int>>;  // cost, (edge, from face)
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
        auto pushEdges = [&](int f) {
            for (int e : E.faceEdge[size_t(f)])
                if (E.faces[size_t(e)].size() == 2) heap.push({cost(e), {e, f}});
        };
        pushEdges(seed);
        while (!heap.empty()) {
            const auto [c, ef] = heap.top();
            heap.pop();
            const auto [e, f] = ef;
            const int g = E.faces[size_t(e)][0] == f ? E.faces[size_t(e)][1] : E.faces[size_t(e)][0];
            if (piece[size_t(g)] >= 0) continue;
            if (o.maxFaces > 0 && int(pc.faces.size()) >= o.maxFaces) break;
            // How far it turns from the piece's first face; a difference of weight counts as turning too.
            double turn = std::acos(std::clamp(N[size_t(g)] * N[size_t(seed)], -1.0, 1.0)) * 180 / ON_PI;
            turn += o.weightScale * std::fabs(weightOf(g) - weightOf(seed));
            if (turn > maxAngle) continue;
            // The edge's ends as corners of f and g.
            const int a = E.ends[size_t(e)].first, b = E.ends[size_t(e)].second;
            int fa = -1, fb = -1, ga = -1, gb = -1;
            for (size_t i = 0; i < pm.f[size_t(f)].size(); ++i) {
                if (pm.f[size_t(f)][i] == a) fa = int(i);
                if (pm.f[size_t(f)][i] == b) fb = int(i);
            }
            for (size_t i = 0; i < pm.f[size_t(g)].size(); ++i) {
                if (pm.f[size_t(g)][i] == a) ga = int(i);
                if (pm.f[size_t(g)][i] == b) gb = int(i);
            }
            if (fa < 0 || fb < 0 || ga < 0 || gb < 0) continue;
            std::vector<ON_2dPoint> lg = local[size_t(g)];
            Motion2 m = motionOf(lg[size_t(ga)], lg[size_t(gb)], flat[size_t(f)][size_t(fa)], flat[size_t(f)][size_t(fb)]);
            std::vector<ON_2dPoint> pts;
            for (const auto& q : lg) pts.push_back(m(q));
            // It must land on the other side of the edge from f (a face turned the other way is mirrored).
            {
                ON_2dPoint cf(0, 0), cg(0, 0);
                for (const auto& q : flat[size_t(f)]) cf += q;
                for (const auto& q : pts) cg += q;
                cf = cf / double(flat[size_t(f)].size()), cg = cg / double(pts.size());
                const ON_2dPoint A = flat[size_t(f)][size_t(fa)], B = flat[size_t(f)][size_t(fb)];
                if (cross2(A, B, cf) * cross2(A, B, cg) > 0) {
                    for (auto& q : lg) q.y = -q.y;
                    m = motionOf(lg[size_t(ga)], lg[size_t(gb)], A, B);
                    pts.clear();
                    for (const auto& q : lg) pts.push_back(m(q));
                }
            }
            bool clash = false;
            cellsOf(pts, keys);
            std::set<int> seen;
            for (long long k : keys) {
                const auto it = pc.grid.find(k);
                if (it == pc.grid.end()) continue;
                for (int h : it->second) {
                    if (clash || !seen.insert(h).second) continue;
                    if (polygonsOverlap(pts, flat[size_t(h)])) clash = true;
                }
            }
            if (clash) {
                ++res.overlaps;
                continue;
            }
            tree[size_t(e)] = 1;
            place(g, pts);
            pushEdges(g);
        }
    }
    // The edges: folds, cuts (numbered, a tab on one side), the outline.
    const double tabW = o.tab < 0 ? 0 : (o.tab > 0 ? o.tab : 0.25 * me);
    std::vector<int> number(E.ends.size(), 0);
    std::vector<int> tabFace(E.ends.size(), -1);
    std::vector<std::vector<std::pair<ON_2dPoint, ON_2dPoint>>> segs(pieces.size());
    res.pieces.resize(pieces.size());
    auto cornerOf = [&](int f, int v) {
        for (size_t i = 0; i < pm.f[size_t(f)].size(); ++i)
            if (pm.f[size_t(f)][i] == v) return int(i);
        return -1;
    };
    // A face's side along edge (a, b) in the face's own order (the face on its left).
    auto side = [&](int f, int a, int b, ON_2dPoint& A, ON_2dPoint& B) {
        const int ia = cornerOf(f, a), ib = cornerOf(f, b);
        const int n = int(pm.f[size_t(f)].size());
        const bool forward = (ia + 1) % n == ib;
        A = flat[size_t(f)][size_t(forward ? ia : ib)];
        B = flat[size_t(f)][size_t(forward ? ib : ia)];
        return forward;
    };
    std::vector<std::vector<std::vector<ON_2dPoint>>> tabShapes(pieces.size());
    int nextNumber = 1;
    for (size_t e = 0; e < E.ends.size(); ++e) {
        const auto& fs = E.faces[e];
        const int a = E.ends[e].first, b = E.ends[e].second;
        if (fs.size() != 2) {
            for (int f : fs) {
                ON_2dPoint A, B;
                side(f, a, b, A, B);
                segs[size_t(piece[size_t(f)])].push_back({A, B});
            }
            continue;
        }
        const int f = fs[0], g = fs[1];
        const ON_2dPoint Af = flat[size_t(f)][size_t(cornerOf(f, a))], Bf = flat[size_t(f)][size_t(cornerOf(f, b))];
        const ON_2dPoint Ag = flat[size_t(g)][size_t(cornerOf(g, a))], Bg = flat[size_t(g)][size_t(cornerOf(g, b))];
        const bool same = piece[size_t(f)] == piece[size_t(g)];
        const double gap = std::max(Af.DistanceTo(Ag), Bf.DistanceTo(Bg));
        if (same && (tree[e] || gap <= 1e-6 * std::max(me, 1e-9))) {
            if (dihedral(int(e)) > 0.5) {
                // Mountain when the faces turn away from the printed side (a convex edge, seen from outside).
                const ON_3dVector along = pm.v[size_t(b)] - pm.v[size_t(a)];
                const int ia = cornerOf(f, a), ib = cornerOf(f, b);
                const bool forward = (ia + 1) % int(pm.f[size_t(f)].size()) == ib;
                const double s = (ON_CrossProduct(N[size_t(f)], N[size_t(g)]) * along) * (forward ? 1 : -1);
                auto& pc = res.pieces[size_t(piece[size_t(f)])];
                pc.folds.push_back(ON_Line(ON_3dPoint(Af.x, Af.y, 0), ON_3dPoint(Bf.x, Bf.y, 0)));
                pc.mountain.push_back(s > 0);
            }
            continue;
        }
        if (same) res.pieces[size_t(piece[size_t(f)])].stretch = std::max(res.pieces[size_t(piece[size_t(f)])].stretch, gap);
        number[e] = nextNumber++;
        ++res.cuts;
        // The tab on the face of the lower piece (inside one piece, the lower face); if it would lie over the piece
        // itself, on the other side; if over both, none (glued edge to edge).
        const int first = (piece[size_t(f)] < piece[size_t(g)] || (same && f < g)) ? f : g;
        auto tabOf = [&](int h, std::vector<ON_2dPoint>& shape) {
            ON_2dPoint A, B;
            side(h, a, b, A, B);
            ON_2dVector dir = B - A;
            const double len = dir.Length();
            if (!(len > 0) || !(tabW > 0)) return false;
            dir = dir / len;
            const ON_2dVector out(dir.y, -dir.x);  // the face is on the left: out is to the right
            const double w = std::min(tabW, 0.6 * len);
            const double sl = std::min(w, 0.3 * len);
            shape = {A, A + out * w + dir * sl, B + out * w - dir * sl, B};
            const Piece& pc = pieces[size_t(piece[size_t(h)])];
            cellsOf(shape, keys);
            std::set<int> seen;
            for (long long k : keys) {
                const auto it = pc.grid.find(k);
                if (it == pc.grid.end()) continue;
                for (int x : it->second)
                    if (x != h && seen.insert(x).second && polygonsOverlap(shape, flat[size_t(x)])) return false;
            }
            for (const auto& other : tabShapes[size_t(piece[size_t(h)])])
                if (polygonsOverlap(shape, other)) return false;
            return true;
        };
        std::vector<ON_2dPoint> shape;
        int tabAt = -1;
        if (tabOf(first, shape)) tabAt = first;
        else if (tabOf(first == f ? g : f, shape)) tabAt = first == f ? g : f;
        else if (tabW > 0) ++res.tabless;
        tabFace[e] = tabAt;
        for (int h : {f, g}) {
            ON_2dPoint A, B;
            side(h, a, b, A, B);
            auto& pc = res.pieces[size_t(piece[size_t(h)])];
            ON_2dPoint c(0, 0);
            for (const auto& q : flat[size_t(h)]) c += q;
            c = c / double(flat[size_t(h)].size());
            if (h == tabAt) {
                for (size_t i = 0; i + 1 < shape.size(); ++i) segs[size_t(piece[size_t(h)])].push_back({shape[i], shape[i + 1]});
                tabShapes[size_t(piece[size_t(h)])].push_back(shape);
                ON_Polyline tab;
                for (const auto& q : shape) tab.Append(ON_3dPoint(q.x, q.y, 0));
                pc.tabs.push_back(tab);
                const ON_2dPoint at = 0.25 * (shape[0] + shape[1] + shape[2] + shape[3]);
                pc.labels.push_back({ON_3dPoint(at.x, at.y, 0), std::to_string(number[e])});
                // The edge itself is a fold line where the tab turns under.
                pc.folds.push_back(ON_Line(ON_3dPoint(A.x, A.y, 0), ON_3dPoint(B.x, B.y, 0)));
                pc.mountain.push_back(false);
            } else {
                segs[size_t(piece[size_t(h)])].push_back({A, B});
                const ON_2dPoint at = 0.5 * (A + B) + (c - 0.5 * (A + B)) * 0.3;
                pc.labels.push_back({ON_3dPoint(at.x, at.y, 0), std::to_string(number[e])});
            }
        }
    }
    // Each piece: its faces, outline loops.
    for (size_t p = 0; p < pieces.size(); ++p) {
        UnfoldPiece& up = res.pieces[p];
        up.faces = pieces[p].faces;
        up.outline = chain(segs[p], 1e-6 * std::max(me, 1e-9));
    }
    // Laid out in rows: each piece's outline points.
    std::vector<std::vector<ON_2dPoint>> shapes;
    for (const auto& up : res.pieces) {
        std::vector<ON_2dPoint> s;
        for (const auto& loop : up.outline)
            for (int i = 0; i < loop.Count(); ++i) s.push_back(ON_2dPoint(loop[i].x, loop[i].y));
        for (int f : up.faces)
            for (const auto& q : flat[size_t(f)]) s.push_back(q);
        shapes.push_back(std::move(s));
    }
    LayoutSettings ls;
    ls.spacing = o.spacing > 0 ? o.spacing : 0.6 * me;
    ls.sheetWidth = o.sheetWidth;
    ls.turn = true;
    const LayoutResult lr = layoutFlat(shapes, ls);
    for (size_t p = 0; p < res.pieces.size() && p < lr.places.size(); ++p) {
        UnfoldPiece& up = res.pieces[p];
        ON_Xform rot;
        rot.Rotation(lr.places[p].angle, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const ON_Xform x = ON_Xform::TranslationTransformation(lr.places[p].move.x, lr.places[p].move.y, 0) * rot;
        for (auto& l : up.outline) l.Transform(x);
        for (auto& l : up.tabs) l.Transform(x);
        for (auto& l : up.folds) l.Transform(x);
        for (auto& [pt, s] : up.labels) pt.Transform(x);
        PolyMesh fm;
        for (int f : up.faces) {
            std::vector<int> face;
            for (const auto& q : flat[size_t(f)]) {
                ON_3dPoint P(q.x, q.y, 0);
                P.Transform(x);
                fm.v.push_back(P);
                face.push_back(int(fm.v.size()) - 1);
            }
            fm.f.push_back(face);
        }
        fm.resetParents();
        up.flat = meshFromPoly(weldPoints(fm, 1e-6 * std::max(me, 1e-9)));
        for (int& f : up.faces) f = pm.parent[size_t(f)];
    }
    res.pieceOf.assign(input.f.size(), -1);
    for (size_t p = 0; p < res.pieces.size(); ++p)
        for (int f : res.pieces[p].faces)
            if (f >= 0 && size_t(f) < res.pieceOf.size() && res.pieceOf[size_t(f)] < 0) res.pieceOf[size_t(f)] = int(p);
    for (auto& up : res.pieces) {
        std::sort(up.faces.begin(), up.faces.end());
        up.faces.erase(std::unique(up.faces.begin(), up.faces.end()), up.faces.end());
    }
    return res;
}

// ---------------------------------------------------------------- planarising

namespace {

// Eigenvectors of a symmetric 3 × 3 matrix (Jacobi); values ascending, vectors as columns.
void eigen3(double a[3][3], double val[3], double vec[3][3])
{
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) vec[i][j] = i == j ? 1 : 0;
    for (int sweepN = 0; sweepN < 50; ++sweepN) {
        const double off = std::fabs(a[0][1]) + std::fabs(a[0][2]) + std::fabs(a[1][2]);
        if (off < 1e-300) break;
        for (int p = 0; p < 2; ++p)
            for (int q = p + 1; q < 3; ++q) {
                if (std::fabs(a[p][q]) < 1e-300) continue;
                const double theta = (a[q][q] - a[p][p]) / (2 * a[p][q]);
                const double t = (theta >= 0 ? 1 : -1) / (std::fabs(theta) + std::sqrt(theta * theta + 1));
                const double c = 1 / std::sqrt(t * t + 1), s = t * c;
                for (int k = 0; k < 3; ++k) {
                    const double akp = a[k][p], akq = a[k][q];
                    a[k][p] = c * akp - s * akq;
                    a[k][q] = s * akp + c * akq;
                }
                for (int k = 0; k < 3; ++k) {
                    const double apk = a[p][k], aqk = a[q][k];
                    a[p][k] = c * apk - s * aqk;
                    a[q][k] = s * apk + c * aqk;
                }
                for (int k = 0; k < 3; ++k) {
                    const double vkp = vec[k][p], vkq = vec[k][q];
                    vec[k][p] = c * vkp - s * vkq;
                    vec[k][q] = s * vkp + c * vkq;
                }
            }
    }
    for (int i = 0; i < 3; ++i) val[i] = a[i][i];
    // Sort ascending.
    for (int i = 0; i < 2; ++i)
        for (int j = i + 1; j < 3; ++j)
            if (val[j] < val[i]) {
                std::swap(val[i], val[j]);
                for (int k = 0; k < 3; ++k) std::swap(vec[k][i], vec[k][j]);
            }
}

}  // namespace

ON_Plane bestPlane(const std::vector<ON_3dPoint>& p)
{
    ON_3dPoint c(0, 0, 0);
    for (const auto& q : p) c += q;
    if (p.empty()) return ON_Plane::World_xy;
    c = c / double(p.size());
    double a[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}};
    for (const auto& q : p) {
        const double d[3] = {q.x - c.x, q.y - c.y, q.z - c.z};
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j) a[i][j] += d[i] * d[j];
    }
    double val[3], vec[3][3];
    eigen3(a, val, vec);
    ON_3dVector n(vec[0][0], vec[1][0], vec[2][0]);
    if (!n.Unitize()) n = ON_3dVector::ZAxis;
    // Facing the way the polygon turns (Newell), so the plane's normal agrees with the face's.
    ON_3dVector newell(0, 0, 0);
    for (size_t i = 0; i < p.size(); ++i) {
        const ON_3dPoint& u = p[i];
        const ON_3dPoint& w = p[(i + 1) % p.size()];
        newell.x += (u.y - w.y) * (u.z + w.z), newell.y += (u.z - w.z) * (u.x + w.x), newell.z += (u.x - w.x) * (u.y + w.y);
    }
    if (newell * n < 0) n = -n;
    return ON_Plane(c, n);
}

PolyMesh planarize(const PolyMesh& pm, int iterations, double closeness, bool fixBorders, double tol, PlanarizeReport* rep)
{
    PolyMesh m = pm;
    const PolyEdges E = polyEdges(pm);
    const std::vector<bool> border = borderPoints(pm, E);
    const double pull = std::clamp(closeness, 0.0, 1.0);
    auto worstOf = [&](const PolyMesh& x, std::vector<double>* per) {
        double w = 0;
        if (per) per->assign(x.f.size(), 0);
        for (size_t f = 0; f < x.f.size(); ++f) {
            if (x.f[f].size() <= 3) continue;
            std::vector<ON_3dPoint> p;
            for (int i : x.f[f]) p.push_back(x.v[size_t(i)]);
            const ON_Plane pl = bestPlane(p);
            double d = 0;
            for (const auto& q : p) d = std::max(d, std::fabs(pl.DistanceTo(q)));
            if (per) (*per)[f] = d;
            w = std::max(w, d);
        }
        return w;
    };
    PlanarizeReport r;
    r.worstBefore = worstOf(m, nullptr);
    int it = 0;
    double worst = r.worstBefore;
    const double kHold = 0.01;
    // Each round: every face's best plane, then every point put where its faces' planes meet best (least squares of its
    // distances to them, a little held to where it is so nearly parallel planes do not throw it far). A point with three
    // faces (a dual mesh's) goes to the corner of its three planes in one step.
    for (; it < iterations && worst > tol; ++it) {
        std::vector<ON_3dVector> fn(m.f.size());
        std::vector<double> fd(m.f.size());
        for (size_t f = 0; f < m.f.size(); ++f) {
            std::vector<ON_3dPoint> p;
            for (int i : m.f[f]) p.push_back(m.v[size_t(i)]);
            const ON_Plane pl = bestPlane(p);
            fn[f] = pl.zaxis, fd[f] = ON_3dVector(pl.origin) * pl.zaxis;
        }
        std::vector<std::array<double, 9>> A(m.v.size(), std::array<double, 9>{});
        std::vector<ON_3dVector> b(m.v.size(), ON_3dVector::ZeroVector);
        std::vector<int> count(m.v.size(), 0);
        for (size_t f = 0; f < m.f.size(); ++f)
            for (int i : m.f[f]) {
                const ON_3dVector& n = fn[f];
                const double c[3] = {n.x, n.y, n.z};
                for (int r0 = 0; r0 < 3; ++r0)
                    for (int c0 = 0; c0 < 3; ++c0) A[size_t(i)][size_t(3 * r0 + c0)] += c[r0] * c[c0];
                b[size_t(i)] += fd[f] * n;
                ++count[size_t(i)];
            }
        for (size_t i = 0; i < m.v.size(); ++i) {
            if (!count[i] || (fixBorders && border[i])) continue;
            const double lam = kHold * count[i];
            ON_Matrix M(3, 3);
            for (int r0 = 0; r0 < 3; ++r0)
                for (int c0 = 0; c0 < 3; ++c0) M[r0][c0] = A[i][size_t(3 * r0 + c0)] + (r0 == c0 ? lam : 0);
            const ON_3dVector rhs = b[i] + lam * ON_3dVector(m.v[i]);
            if (!M.Invert(1e-14)) continue;
            ON_3dVector x;
            x.x = M[0][0] * rhs.x + M[0][1] * rhs.y + M[0][2] * rhs.z;
            x.y = M[1][0] * rhs.x + M[1][1] * rhs.y + M[1][2] * rhs.z;
            x.z = M[2][0] * rhs.x + M[2][1] * rhs.y + M[2][2] * rhs.z;
            m.v[i] = (1 - pull) * ON_3dPoint(x) + pull * ON_3dVector(pm.v[i]);
        }
        if (it % 4 == 3 || it + 1 == iterations) worst = worstOf(m, nullptr);
    }
    r.iterations = it;
    r.worst = worstOf(m, &r.perFace);
    if (rep) *rep = r;
    return m;
}

// ---------------------------------------------------------------- lattices

namespace {

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    // Ericson, Real-Time Collision Detection 5.1.5.
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + ab * (d1 / (d1 - d3));
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double den = 1 / (va + vb + vc);
    return a + ab * (vb * den) + ac * (vc * den);
}

}  // namespace

LatticeResult latticeBetween(const PolyMesh& a, const PolyMesh& b, int layers, LatticePattern pattern, double radius)
{
    LatticeResult r;
    layers = std::clamp(layers, 1, 64);
    std::vector<ON_3dPoint> pb(a.v.size());
    r.matched = a.v.size() == b.v.size() && a.f == b.f;
    if (r.matched) {
        pb = b.v;
    } else {
        const PolyMesh t = trianglesOf(b);
        const double cell = std::max(meanEdge(t), 1e-9) * 2;
        PointHash h(cell);
        for (size_t f = 0; f < t.f.size(); ++f) h.add(faceCentre(t, int(f)), int(f));
        for (size_t i = 0; i < a.v.size(); ++i) {
            double best = ON_DBL_MAX;
            ON_3dPoint at = a.v[i];
            for (int reach = 1; reach <= 64 && best == ON_DBL_MAX; reach *= 2)
                h.near(a.v[i], reach, [&](int f) {
                    const auto& fc = t.f[size_t(f)];
                    const ON_3dPoint q = closestOnTriangle(a.v[i], t.v[size_t(fc[0])], t.v[size_t(fc[1])], t.v[size_t(fc[2])]);
                    const double d = q.DistanceTo(a.v[i]);
                    if (d < best) best = d, at = q;
                });
            if (best == ON_DBL_MAX)
                for (size_t f = 0; f < t.f.size(); ++f) {
                    const auto& fc = t.f[f];
                    const ON_3dPoint q = closestOnTriangle(a.v[i], t.v[size_t(fc[0])], t.v[size_t(fc[1])], t.v[size_t(fc[2])]);
                    const double d = q.DistanceTo(a.v[i]);
                    if (d < best) best = d, at = q;
                }
            pb[i] = at;
        }
    }
    const size_t nv = a.v.size();
    std::vector<ON_3dPoint> nodes;
    for (int k = 0; k <= layers; ++k)
        for (size_t i = 0; i < nv; ++i) nodes.push_back(a.v[i] + (pb[i] - a.v[i]) * (double(k) / layers));
    auto id = [&](int k, int i) { return k * int(nv) + i; };
    std::set<std::pair<int, int>> seen;
    std::vector<std::pair<int, int>> struts;
    auto add = [&](int x, int y) {
        if (x == y) return;
        if (seen.insert({std::min(x, y), std::max(x, y)}).second) struts.push_back({x, y});
    };
    const PolyEdges E = polyEdges(a);
    for (int k = 0; k <= layers; ++k)
        for (const auto& [i, j] : E.ends) add(id(k, i), id(k, j));
    const bool cross = pattern == LatticePattern::Cross || pattern == LatticePattern::Octet;
    const bool pyramid = pattern == LatticePattern::Pyramid || pattern == LatticePattern::Octet;
    for (int k = 0; k < layers; ++k) {
        if (pattern == LatticePattern::Vertical || cross)
            for (size_t i = 0; i < nv; ++i) add(id(k, int(i)), id(k + 1, int(i)));
        if (cross)
            for (const auto& [i, j] : E.ends) add(id(k, i), id(k + 1, j)), add(id(k, j), id(k + 1, i));
        if (pyramid)
            for (size_t f = 0; f < a.f.size(); ++f) {
                ON_3dPoint c(0, 0, 0);
                for (int i : a.f[f]) c += 0.5 * (nodes[size_t(id(k, i))] + ON_3dVector(nodes[size_t(id(k + 1, i))]));
                nodes.push_back(c / double(a.f[f].size()));
                const int ci = int(nodes.size()) - 1;
                for (int i : a.f[f]) add(ci, id(k, i)), add(ci, id(k + 1, i));
            }
    }
    std::vector<char> usedNode(nodes.size(), 0);
    for (const auto& [x, y] : struts) {
        r.struts.push_back(ON_Line(nodes[size_t(x)], nodes[size_t(y)]));
        usedNode[size_t(x)] = usedNode[size_t(y)] = 1;
    }
    for (size_t i = 0; i < nodes.size(); ++i)
        if (usedNode[i]) r.nodes.push_back(nodes[i]);
    if (radius > 0) {
        const auto prof = roundProfile(radius, 6);
        for (const ON_Line& l : r.struts) {
            if (!(l.Length() > 0)) continue;
            ON_Polyline p;
            p.Append(l.from);
            p.Append(l.to);
            sweep(r.solid, p, {}, prof, false);
        }
        // A small ball at each node (an octahedron-like round of 6 × 4).
        for (const ON_3dPoint& c : r.nodes) {
            const int base = r.solid.m_V.Count();
            const double R = 1.35 * radius;
            const int segU = 6, segV = 4;
            r.solid.m_V.Append(ON_3fPoint(c + ON_3dVector(0, 0, R)));
            for (int j = 1; j < segV; ++j)
                for (int i = 0; i < segU; ++i) {
                    const double th = ON_PI * j / segV, ph = 2 * ON_PI * i / segU;
                    r.solid.m_V.Append(ON_3fPoint(c + R * ON_3dVector(std::sin(th) * std::cos(ph), std::sin(th) * std::sin(ph), std::cos(th))));
                }
            r.solid.m_V.Append(ON_3fPoint(c - ON_3dVector(0, 0, R)));
            const int bottom = r.solid.m_V.Count() - 1;
            for (int i = 0; i < segU; ++i) r.solid.SetTriangle(r.solid.m_F.Count(), base, base + 1 + i, base + 1 + (i + 1) % segU);
            for (int j = 0; j + 1 < segV - 1; ++j)
                for (int i = 0; i < segU; ++i) {
                    const int p0 = base + 1 + j * segU + i, p1 = base + 1 + j * segU + (i + 1) % segU;
                    r.solid.SetQuad(r.solid.m_F.Count(), p0, p0 + segU, p1 + segU, p1);
                }
            const int last = base + 1 + (segV - 2) * segU;
            for (int i = 0; i < segU; ++i) r.solid.SetTriangle(r.solid.m_F.Count(), bottom, last + (i + 1) % segU, last + i);
        }
        if (r.solid.m_F.Count()) {
            r.solid.ComputeFaceNormals();
            r.solid.ComputeVertexNormals();
        }
    }
    return r;
}

}  // namespace dn::nodes::craft
