// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Even triangles (docs/commands/remesh_retopo.md). See IsoRemesh.h.
#include "core/IsoRemesh.h"

#include <cstdlib>
#include <cstdio>
#include <chrono>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "core/MeshWeld.h"

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;
using Tri = std::array<int, 3>;

inline std::uint64_t key(int a, int b)
{
    if (a > b) std::swap(a, b);
    return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}
inline V3 normalOf(const P3& a, const P3& b, const P3& c) { return ON_CrossProduct(b - a, c - a); }

// An edge's faces: two kept in place (card 39W2: a vector for each edge made every pass slow), more only on a
// non-manifold edge.
struct EdgeFaces {
    int two[2] = {-1, -1};
    int n = 0;
    std::vector<int> more;
    void push_back(int f)
    {
        if (n < 2) two[n] = f;
        else more.push_back(f);
        ++n;
    }
    size_t size() const { return size_t(n); }
    int operator[](size_t i) const { return i < 2 ? two[i] : more[i - 2]; }
    struct It {
        const EdgeFaces* e;
        size_t i;
        int operator*() const { return (*e)[i]; }
        It& operator++()
        {
            ++i;
            return *this;
        }
        bool operator!=(const It& o) const { return i != o.i; }
    };
    It begin() const { return {this, 0}; }
    It end() const { return {this, size()}; }
};

// Card 39W2: the input's feature lines, for putting a point that slid along one back on it.
struct FeatureLines {
    std::vector<std::array<P3, 2>> segs;
    std::vector<int> segLine;
    double cell = 1;
    std::unordered_map<std::uint64_t, std::vector<int>> grid;  // cells along each segment (sampled)
    static std::uint64_t ck(long x, long y, long z)
    {
        return (std::uint64_t(x & 0x1fffff) << 42) | (std::uint64_t(y & 0x1fffff) << 21) | std::uint64_t(z & 0x1fffff);
    }
    long c(double v) const { return long(std::floor(v / cell)); }
    void add(const P3& a, const P3& b, int line)
    {
        const int id = int(segs.size());
        segs.push_back({a, b});
        segLine.push_back(line);
        const int n = std::max(1, int(std::ceil(a.DistanceTo(b) / (0.5 * cell))));
        std::uint64_t last = ~std::uint64_t(0);
        for (int i = 0; i <= n; ++i) {
            const P3 p = a + (double(i) / n) * (b - a);
            const std::uint64_t k = ck(c(p.x), c(p.y), c(p.z));
            if (k == last) continue;
            last = k;
            auto& v = grid[k];
            if (v.empty() || v.back() != id) v.push_back(id);
        }
    }
    static P3 onSegment(const P3& p, const P3& a, const P3& b)
    {
        const V3 d = b - a;
        const double l2 = d * d;
        if (l2 <= 0) return a;
        return a + d * std::clamp(((p - a) * d) / l2, 0.0, 1.0);
    }
    // The nearest point of line `line` (p itself when there is none).
    P3 nearest(const P3& p, int line) const
    {
        P3 best = p;
        double bd = 1e300;
        const long x0 = c(p.x), y0 = c(p.y), z0 = c(p.z);
        for (int ring = 1; ring <= 4 && bd == 1e300; ring *= 2)
            for (long x = x0 - ring; x <= x0 + ring; ++x)
                for (long y = y0 - ring; y <= y0 + ring; ++y)
                    for (long z = z0 - ring; z <= z0 + ring; ++z) {
                        auto found = grid.find(ck(x, y, z));
                        if (found == grid.end()) continue;
                        for (int sgi : found->second) {
                            if (segLine[size_t(sgi)] != line) continue;
                            const P3 q = onSegment(p, segs[size_t(sgi)][0], segs[size_t(sgi)][1]);
                            const double d = p.DistanceToSquared(q);
                            if (d < bd) bd = d, best = q;
                        }
                    }
        if (bd == 1e300)
            for (size_t i = 0; i < segs.size(); ++i) {
                if (segLine[i] != line) continue;
                const P3 q = onSegment(p, segs[i][0], segs[i][1]);
                const double d = p.DistanceToSquared(q);
                if (d < bd) bd = d, best = q;
            }
        return best;
    }
};

struct Work {
    std::vector<P3> V;
    std::vector<Tri> F;          // F[f][0] < 0: gone
    std::vector<char> locked;    // on an open (or crowded) edge: not moved, not collapsed
    std::vector<char> gone;      // points collapsed away
    // Card 39W2 (only with IsoRemeshSettings::featureAngle > 0): feature edges and the line each is on; each point's kind
    // (0 free, 1 on a feature line, 2 a corner of the lines) and line (kind 1).
    std::unordered_map<std::uint64_t, int> feat;
    std::vector<char> kind;
    std::vector<int> vline;
    FeatureLines lines;

    bool isFeat(std::uint64_t k) const { return !feat.empty() && feat.count(k) > 0; }

    bool alive(size_t f) const { return F[f][0] >= 0; }

    // Faces of each edge (alive ones).
    std::unordered_map<std::uint64_t, EdgeFaces> edges() const
    {
        std::unordered_map<std::uint64_t, EdgeFaces> e;
        e.reserve(F.size() * 2);
        for (size_t f = 0; f < F.size(); ++f) {
            if (!alive(f)) continue;
            for (int k = 0; k < 3; ++k) e[key(F[f][size_t(k)], F[f][size_t((k + 1) % 3)])].push_back(int(f));
        }
        return e;
    }
    std::vector<std::vector<int>> vertexFaces() const
    {
        std::vector<std::vector<int>> vf(V.size());
        for (size_t f = 0; f < F.size(); ++f)
            if (alive(f))
                for (int v : F[f]) vf[size_t(v)].push_back(int(f));
        return vf;
    }
    void lockOpen()
    {
        locked.assign(V.size(), 0);
        for (const auto& [k, fs] : edges())
            if (fs.size() != 2) {
                locked[size_t(k >> 32)] = 1;
                locked[size_t(k & 0xffffffffu)] = 1;
            }
    }
};

// Edges longer than `hi` halved (both faces cut through the new point), longest first, until none is.
void splitLong(Work& W, double hi)
{
    for (int pass = 0; pass < 12; ++pass) {
        const auto E = W.edges();
        std::vector<std::pair<double, std::uint64_t>> longOnes;
        for (const auto& [k, fs] : E) {
            const double l = W.V[size_t(k >> 32)].DistanceTo(W.V[size_t(k & 0xffffffffu)]);
            if (l > hi) longOnes.push_back({l, k});
        }
        if (longOnes.empty()) return;
        std::sort(longOnes.begin(), longOnes.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        std::vector<char> touched(W.F.size(), 0);
        for (const auto& [l, k] : longOnes) {
            const auto& fs = E.at(k);
            bool ok = true;
            for (int f : fs) ok = ok && !touched[size_t(f)];
            if (!ok) continue;
            const int a = int(k >> 32), b = int(k & 0xffffffffu);
            const int m = int(W.V.size());
            W.V.push_back(0.5 * (W.V[size_t(a)] + W.V[size_t(b)]));
            W.locked.push_back(fs.size() != 2 ? 1 : 0);
            W.gone.push_back(0);
            if (!W.feat.empty()) {
                W.kind.push_back(0);
                W.vline.push_back(-1);
                if (auto fe = W.feat.find(k); fe != W.feat.end()) {
                    // A feature edge halved: both halves feature edges of its line, the new point on that line.
                    const int line = fe->second;
                    W.feat.erase(fe);
                    W.feat[key(a, m)] = line;
                    W.feat[key(m, b)] = line;
                    W.kind.back() = 1;
                    W.vline.back() = line;
                }
            }
            for (int f : fs) {
                Tri t = W.F[size_t(f)];
                int s = 0;
                for (; s < 3; ++s)
                    if (key(t[size_t(s)], t[size_t((s + 1) % 3)]) == k) break;
                const int p = t[size_t(s)], q = t[size_t((s + 1) % 3)], r = t[size_t((s + 2) % 3)];
                W.F[size_t(f)] = {p, m, r};
                W.F.push_back({m, q, r});
                touched[size_t(f)] = 1;
                touched.push_back(1);
            }
        }
    }
}

// Edges shorter than `lo` collapsed to their middle where that keeps the mesh sound, shortest first.
// `vf`: each point's faces (Work::vertexFaces), or what an earlier pass left of them: a face gone is passed over, and a
// point's faces need not be in order.
// 2026-12-24 (the voxel copy QuadRemesh makes of a bust, 400,000 faces: 7.5 s of its 17 were here, 30 passes): a
// pass made a map of every edge and every point's faces afresh to find the few short edges. Now the short edges are
// taken from the faces themselves (one met by exactly two faces is an edge with two faces), and the points' faces
// are kept from pass to pass. The same edges in the same order, so the same mesh.
int collapseShort(Work& W, double lo, double hi, std::vector<std::vector<int>>& vf)
{
    int collapsed = 0;
    std::vector<std::pair<double, std::uint64_t>> met;
    for (size_t f = 0; f < W.F.size(); ++f) {
        if (!W.alive(f)) continue;
        for (int i = 0; i < 3; ++i) {
            const std::uint64_t k = key(W.F[f][size_t(i)], W.F[f][size_t((i + 1) % 3)]);
            const double l = W.V[size_t(k >> 32)].DistanceTo(W.V[size_t(k & 0xffffffffu)]);
            if (l < lo) met.push_back({l, k});
        }
    }
    std::sort(met.begin(), met.end());
    std::vector<std::pair<double, std::uint64_t>> shortOnes;
    for (size_t i = 0; i < met.size();) {
        size_t j = i;
        while (j < met.size() && met[j].second == met[i].second) ++j;
        if (j - i == 2) shortOnes.push_back(met[i]);
        i = j;
    }
    std::vector<char> dirty(W.V.size(), 0);
    // The lists an edge needs, kept from edge to edge (a new one each time was a large part of a pass).
    std::vector<int> fa, fb, na, nb, fc, nc, shared, common;
    auto facesOf = [&](int v, std::vector<int>& out) {
        out.clear();
        for (int f : vf[size_t(v)])
            if (W.alive(size_t(f))) out.push_back(f);
    };
    auto ring = [&](const std::vector<int>& fs, int v, std::vector<int>& n) {
        n.clear();
        for (int f : fs)
            for (int u : W.F[size_t(f)])
                if (u != v) n.push_back(u);
        std::sort(n.begin(), n.end());
        n.erase(std::unique(n.begin(), n.end()), n.end());
    };
    for (const auto& [l, k] : shortOnes) {
        int a = int(k >> 32), b = int(k & 0xffffffffu);
        if (dirty[size_t(a)] || dirty[size_t(b)] || W.locked[size_t(a)] || W.locked[size_t(b)]) continue;
        // Card 39W2: a feature point keeps its place (b goes into a; a corner never goes); two feature points only along
        // their feature edge.
        const bool featEdge = W.isFeat(k);
        if (!W.feat.empty()) {
            if (W.kind[size_t(b)] > W.kind[size_t(a)]) std::swap(a, b);
            if (W.kind[size_t(b)] == 2 || (W.kind[size_t(b)] > 0 && !featEdge)) continue;
        }
        facesOf(a, fa);
        facesOf(b, fb);
        shared.clear();
        for (int f : fa)
            for (int v : W.F[size_t(f)])
                if (v == b) shared.push_back(f);
        if (shared.size() != 2) continue;
        ring(fa, a, na);
        ring(fb, b, nb);
        common.clear();
        std::set_intersection(na.begin(), na.end(), nb.begin(), nb.end(), std::back_inserter(common));
        if (common.size() != 2) continue;  // the link condition: only the two opposite points shared
        // The opposite points keep at least three edges.
        bool ok = true;
        for (int c : common) {
            if (!ok) break;
            facesOf(c, fc);
            ring(fc, c, nc);
            ok = nc.size() > 3;
        }
        if (!ok) continue;
        // No new edge between two feature points that is not a feature edge (it would cut across or short a line).
        if (!W.feat.empty() && W.kind[size_t(a)] > 0)
            for (int n : nb)
                if (n != a && W.kind[size_t(n)] > 0 && !std::binary_search(na.begin(), na.end(), n) && !W.isFeat(key(b, n))) ok = false;
        if (!ok) continue;
        // Where the two points go: their middle, else one of them.
        auto works = [&](const P3& m) {
            for (int n : na)
                if (n != b && m.DistanceTo(W.V[size_t(n)]) > hi) return false;
            for (int n : nb)
                if (n != a && m.DistanceTo(W.V[size_t(n)]) > hi) return false;
            // No face turns over.
            for (const auto* fs : {&fa, &fb})
                for (int f : *fs) {
                    if (std::find(shared.begin(), shared.end(), f) != shared.end()) continue;
                    const Tri& t = W.F[size_t(f)];
                    P3 p[3];
                    for (int i = 0; i < 3; ++i) p[i] = (t[size_t(i)] == a || t[size_t(i)] == b) ? m : W.V[size_t(t[size_t(i)])];
                    V3 n0 = normalOf(W.V[size_t(t[0])], W.V[size_t(t[1])], W.V[size_t(t[2])]);
                    V3 n1 = normalOf(p[0], p[1], p[2]);
                    if (!n0.Unitize() || !n1.Unitize() || n0 * n1 < 0.3) return false;
                }
            return true;
        };
        P3 m = 0.5 * (W.V[size_t(a)] + W.V[size_t(b)]);
        if (!W.feat.empty() && W.kind[size_t(a)] != W.kind[size_t(b)]) {
            m = W.V[size_t(a)];
            if (!works(m)) continue;
        } else if (!works(m)) {
            m = W.V[size_t(a)];
            if (!works(m)) {
                m = W.V[size_t(b)];
                if (!works(m)) continue;
            }
        }
        W.V[size_t(a)] = m;
        for (int f : shared) W.F[size_t(f)] = {-1, -1, -1};
        for (int f : fb) {
            if (!W.alive(size_t(f))) continue;
            for (int& v : W.F[size_t(f)])
                if (v == b) v = a;
            vf[size_t(a)].push_back(f);
        }
        if (!W.feat.empty()) {
            // b's feature edges are a's now.
            W.feat.erase(k);
            for (int n : nb) {
                auto fe = W.feat.find(key(b, n));
                if (fe == W.feat.end()) continue;
                const int line = fe->second;
                W.feat.erase(fe);
                if (n != a) W.feat[key(a, n)] = line;
            }
        }
        W.gone[size_t(b)] = 1;
        dirty[size_t(a)] = dirty[size_t(b)] = 1;
        for (int n : na) dirty[size_t(n)] = 1;
        for (int n : nb) dirty[size_t(n)] = 1;
        ++collapsed;
    }
    return collapsed;
}

// Edges flipped where that brings the points nearer six edges each (four on open edges).
void flipEdges(Work& W)
{
    auto E = W.edges();
    std::unordered_set<std::uint64_t> has;
    has.reserve(E.size() * 2);
    std::vector<int> valence(W.V.size(), 0);
    for (const auto& [k, fs] : E) {
        has.insert(k);
        ++valence[size_t(k >> 32)];
        ++valence[size_t(k & 0xffffffffu)];
    }
    auto want = [&](int v) { return W.locked[size_t(v)] ? 4 : 6; };
    std::vector<char> touched(W.F.size(), 0);
    for (const auto& [k, fs] : E) {
        if (fs.size() != 2 || touched[size_t(fs[0])] || touched[size_t(fs[1])] || W.isFeat(k)) continue;
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        // f1 runs a -> b, f2 b -> a.
        int f1 = fs[0], f2 = fs[1];
        auto runs = [&](int f, int x, int y) {
            const Tri& t = W.F[size_t(f)];
            for (int s = 0; s < 3; ++s)
                if (t[size_t(s)] == x && t[size_t((s + 1) % 3)] == y) return true;
            return false;
        };
        if (!runs(f1, a, b)) std::swap(f1, f2);
        if (!runs(f1, a, b) || !runs(f2, b, a)) continue;
        auto third = [&](int f) {
            for (int v : W.F[size_t(f)])
                if (v != a && v != b) return v;
            return -1;
        };
        const int c = third(f1), d = third(f2);
        if (c < 0 || d < 0 || c == d || has.count(key(c, d))) continue;
        // Card 39W2: no edge between two feature points that is not a feature edge (along a line it would make a flat face).
        if (!W.feat.empty() && W.kind[size_t(c)] > 0 && W.kind[size_t(d)] > 0) continue;
        auto dev = [&](int v, int add) {
            const int x = valence[size_t(v)] + add - want(v);
            return x * x;
        };
        const int before = dev(a, 0) + dev(b, 0) + dev(c, 0) + dev(d, 0);
        const int after = dev(a, -1) + dev(b, -1) + dev(c, 1) + dev(d, 1);
        if (after >= before || valence[size_t(a)] <= 3 || valence[size_t(b)] <= 3) continue;
        const P3 &A = W.V[size_t(a)], &B = W.V[size_t(b)], &C = W.V[size_t(c)], &D = W.V[size_t(d)];
        V3 n1 = normalOf(A, B, C), n2 = normalOf(B, A, D), m1 = normalOf(A, D, C), m2 = normalOf(D, B, C);
        if (!n1.Unitize() || !n2.Unitize() || !m1.Unitize() || !m2.Unitize()) continue;
        if (m1 * n1 < 0.2 || m1 * n2 < 0.2 || m2 * n1 < 0.2 || m2 * n2 < 0.2) continue;
        W.F[size_t(f1)] = {a, d, c};
        W.F[size_t(f2)] = {d, b, c};
        touched[size_t(f1)] = touched[size_t(f2)] = 1;
        has.erase(k);
        has.insert(key(c, d));
        --valence[size_t(a)], --valence[size_t(b)], ++valence[size_t(c)], ++valence[size_t(d)];
    }
}

// Points slid along the surface towards their neighbours' mean, then put back on the reference.
void relax(Work& W, const std::function<ON_3dPoint(const ON_3dPoint&)>& project)
{
    const size_t n = W.V.size();
    std::vector<V3> nrm(n, V3(0, 0, 0)), sum(n, V3(0, 0, 0));
    std::vector<int> cnt(n, 0);
    for (size_t f = 0; f < W.F.size(); ++f) {
        if (!W.alive(f)) continue;
        const Tri& t = W.F[f];
        const V3 fn = normalOf(W.V[size_t(t[0])], W.V[size_t(t[1])], W.V[size_t(t[2])]);
        for (int k = 0; k < 3; ++k) {
            nrm[size_t(t[size_t(k)])] += fn;
            // Each edge is seen from both faces: each neighbour counted twice, which the mean does not mind.
            sum[size_t(t[size_t(k)])] += V3(W.V[size_t(t[size_t((k + 1) % 3)])]) + V3(W.V[size_t(t[size_t((k + 2) % 3)])]);
            cnt[size_t(t[size_t(k)])] += 2;
        }
    }
    std::vector<P3> next(W.V);
    // Card 39W2: points on a feature line slide along it (towards the middle of their two neighbours on it) and are put
    // back on the input's line; corners stay.
    std::vector<std::array<int, 2>> along;
    if (!W.feat.empty()) {
        along.assign(n, {-1, -1});
        for (const auto& [k, line] : W.feat) {
            const int a = int(k >> 32), b = int(k & 0xffffffffu);
            for (auto [x, y] : {std::pair{a, b}, std::pair{b, a}}) {
                auto& s = along[size_t(x)];
                if (s[0] < 0) s[0] = y;
                else s[1] = y;
            }
        }
    }
    for (size_t i = 0; i < n; ++i) {
        if (W.gone[i] || W.locked[i] || cnt[i] == 0) continue;
        if (!along.empty() && W.kind[i] == 2) continue;
        if (!along.empty() && W.kind[i] == 1) {
            const auto& s = along[i];
            if (s[0] < 0 || s[1] < 0) continue;
            const P3 &p = W.V[size_t(s[0])], &q = W.V[size_t(s[1])];
            V3 t = q - p;
            if (!t.Unitize()) continue;
            const V3 d = P3(0.5 * (V3(p) + V3(q))) - W.V[i];
            next[i] = W.lines.nearest(W.V[i] + t * (t * d), W.vline[i]);
            continue;
        }
        V3 nv = nrm[i];
        if (!nv.Unitize()) continue;
        V3 d = P3(sum[i] / double(cnt[i])) - W.V[i];
        d -= nv * (nv * d);
        P3 q = W.V[i] + d;
        if (project) q = project(q);
        next[i] = q;
    }
    W.V.swap(next);
}

// Card 39W2: the feature edges (faces turning more than `angle` degrees; open edges are not: their points are locked), the
// corners and the lines between them, numbered; the input's lines kept for putting points back on them.
void findFeatures(Work& W, double angle, double L)
{
    const double cosA = std::cos(angle * ON_PI / 180);
    const size_t nv = W.V.size();
    std::vector<std::vector<int>> fnb(nv);
    // A face flat as a line (a CAD mesher leaves some along a fillet's tangent line) has no normal to go by: no feature
    // edge from it.
    auto normalOfFace = [&](const Tri& t) {
        const P3 &a = W.V[size_t(t[0])], &b = W.V[size_t(t[1])], &c = W.V[size_t(t[2])];
        V3 n = normalOf(a, b, c);
        const double ab = a.DistanceTo(b), bc = b.DistanceTo(c), ca = c.DistanceTo(a);
        const double hi = std::max({ab, bc, ca}), mid = ab + bc + ca - hi - std::min({ab, bc, ca});
        if (!(hi * mid > 0) || n.Length() < 1e-6 * hi * mid || !n.Unitize()) return V3(0, 0, 0);
        return n;
    };
    for (const auto& [k, fs] : W.edges()) {
        if (fs.size() != 2) continue;
        const V3 n0 = normalOfFace(W.F[size_t(fs[0])]), n1 = normalOfFace(W.F[size_t(fs[1])]);
        if (n0.Length() == 0 || n1.Length() == 0 || n0 * n1 >= cosA) continue;
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        W.feat[k] = -1;
        fnb[size_t(a)].push_back(b);
        fnb[size_t(b)].push_back(a);
    }
    W.kind.assign(nv, 0);
    W.vline.assign(nv, -1);
    if (W.feat.empty()) return;
    const double cosTurn = std::cos(35 * ON_PI / 180);
    for (size_t i = 0; i < nv; ++i) {
        const auto& f = fnb[i];
        if (f.empty()) continue;
        W.kind[i] = 2;
        if (f.size() == 2 && !W.locked[i]) {
            V3 d0 = W.V[i] - W.V[size_t(f[0])], d1 = W.V[size_t(f[1])] - W.V[i];
            if (d0.Unitize() && d1.Unitize() && d0 * d1 >= cosTurn) W.kind[i] = 1;
        }
    }
    // Lines: feature edges joined through line points; an edge from corner to corner a line of its own.
    int lines = 0;
    for (auto& [k, line] : W.feat) {
        if (line >= 0) continue;
        std::vector<std::uint64_t> stack{k};
        line = lines;
        while (!stack.empty()) {
            const std::uint64_t e = stack.back();
            stack.pop_back();
            for (int v : {int(e >> 32), int(e & 0xffffffffu)}) {
                if (W.kind[size_t(v)] != 1) continue;
                W.vline[size_t(v)] = lines;
                for (int u : fnb[size_t(v)]) {
                    auto fe = W.feat.find(key(v, u));
                    if (fe->second < 0) {
                        fe->second = lines;
                        stack.push_back(fe->first);
                    }
                }
            }
        }
        ++lines;
    }
    W.lines.cell = std::max(L, 1e-12);
    for (const auto& [k, line] : W.feat) W.lines.add(W.V[size_t(k >> 32)], W.V[size_t(k & 0xffffffffu)], line);
}

}  // namespace

ON_Mesh isotropicRemesh(const ON_Mesh& in, const IsoRemeshSettings& s, const std::function<bool(double)>& progress)
{
    auto go = [&](double f) { return !progress || progress(f); };
    Work W;
    // Points at one place made one.
    ON_Mesh m(in);
    m.DestroyTopology();
    W.V.reserve(size_t(m.m_V.Count()));
    for (int i = 0; i < m.m_V.Count(); ++i) W.V.push_back(m.Vertex(i));
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        W.F.push_back({F.vi[0], F.vi[1], F.vi[2]});
        if (F.IsQuad()) W.F.push_back({F.vi[0], F.vi[2], F.vi[3]});
    }
    for (Tri& t : W.F)
        if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) t = {-1, -1, -1};
    W.gone.assign(W.V.size(), 0);
    W.lockOpen();
    const double L = s.length;
    if (!(L > 0) || W.F.empty()) return in;
    if (s.featureAngle > 0) findFeatures(W, s.featureAngle, L);
    const double hi = 4.0 / 3 * L, lo = 4.0 / 5 * L;
    const int rounds = std::max(1, s.rounds);
    // DNURBS_VOXELREMESH_DEBUG: what each kind of step took over the rounds, to stderr.
    const bool dbg = std::getenv("DNURBS_VOXELREMESH_DEBUG") != nullptr;
    double spent[4] = {0, 0, 0, 0};
    int passes = 0;
    auto last = std::chrono::steady_clock::now();
    auto took = [&](int k) {
        const auto now = std::chrono::steady_clock::now();
        spent[k] += std::chrono::duration<double>(now - last).count();
        last = now;
    };
    for (int r = 0; r < rounds; ++r) {
        last = std::chrono::steady_clock::now();
        splitLong(W, hi);
        took(0);
        if (!go((r + 0.25) / rounds)) return ON_Mesh();
        // Again until few more go (each collapse holds its neighbours back till the next pass).
        auto vf = W.vertexFaces();
        for (int pass = 0, last = -1; pass < 12; ++pass) {
            const int n = collapseShort(W, lo, hi, vf);
            ++passes;
            if (n == 0 || (last >= 0 && n < last / 20)) break;
            last = n;
        }
        took(1);
        if (!go((r + 0.5) / rounds)) return ON_Mesh();
        flipEdges(W);
        took(2);
        relax(W, s.project);
        took(3);
        if (!go((r + 1.0) / rounds)) return ON_Mesh();
    }
    if (dbg)
        std::fprintf(stderr, "  even triangles, %d rounds: long edges split %.2f s, short ones collapsed %.2f s (%d passes), edges flipped %.2f s, points evened %.2f s\n",
                     rounds, spent[0], spent[1], passes, spent[2], spent[3]);
    // Points no face uses dropped.
    std::vector<int> map(W.V.size(), -1);
    ON_Mesh out;
    for (const Tri& t : W.F) {
        if (t[0] < 0) continue;
        int vi[3];
        for (int k = 0; k < 3; ++k) {
            int& mm = map[size_t(t[size_t(k)])];
            if (mm < 0) {
                mm = out.m_V.Count();
                out.SetVertex(mm, W.V[size_t(t[size_t(k)])]);
            }
            vi[k] = mm;
        }
        out.SetTriangle(out.m_F.Count(), vi[0], vi[1], vi[2]);
    }
    rebuildMeshNormals(out);
    return out;
}

}  // namespace dn
