// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// QuadRemesh's global layout: a seamless grid parametrization of a cross field. See QuadParam.h.
#include "core/QuadParam.h"
#include "core/SparseSchur.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <numeric>
#include <tuple>
#include <unordered_map>

namespace dn {

namespace {

using V3 = ON_3dVector;
using P3 = ON_3dPoint;

inline double dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(const V3& a, const V3& b) { return V3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline V3 unit(const V3& v)
{
    const double l = v.Length();
    return l > 1e-300 ? v / l : V3(0, 0, 0);
}
inline std::uint64_t ekey(int a, int b)
{
    if (a > b) std::swap(a, b);
    return (std::uint64_t(unsigned(a)) << 32) | unsigned(b);
}
inline int mod4(int r) { return ((r % 4) + 4) % 4; }

// 2 x 2 matrices, row-major: [a b; c d].
struct M2 {
    double a = 0, b = 0, c = 0, d = 0;
    static M2 I() { return {1, 0, 0, 1}; }
    // A quarter turn of the grid, r times: (u, v) -> (v, -u).
    static M2 R(int r)
    {
        switch (mod4(r)) {
            case 0: return {1, 0, 0, 1};
            case 1: return {0, 1, -1, 0};
            case 2: return {-1, 0, 0, -1};
            default: return {0, -1, 1, 0};
        }
    }
    M2 operator*(const M2& o) const { return {a * o.a + b * o.c, a * o.b + b * o.d, c * o.a + d * o.c, c * o.b + d * o.d}; }
    M2 operator+(const M2& o) const { return {a + o.a, b + o.b, c + o.c, d + o.d}; }
    M2 operator-(const M2& o) const { return {a - o.a, b - o.b, c - o.c, d - o.d}; }
    M2 operator-() const { return {-a, -b, -c, -d}; }
    M2 T() const { return {a, c, b, d}; }
    bool zero() const { return std::abs(a) + std::abs(b) + std::abs(c) + std::abs(d) < 1e-12; }
};

struct UF {
    std::vector<int> p;
    explicit UF(size_t n) : p(n) { std::iota(p.begin(), p.end(), 0); }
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

struct Edge {
    int a = -1, b = -1;   // a < b
    int f[2] = {-1, -1};  // faces; f[0] first seen
    int n = 0;            // how many faces
    bool interior = false;
    int r = 0;            // quarter turns from f[0]'s cross to f[1]'s
    bool tree = false, cut = false, iso = false;
};

// A copy's (u, v) as R^rot times its point's root (u, v) plus steps of cut runs: sum M * t_chain.
struct Expr {
    int rot = 0;
    std::vector<std::pair<int, M2>> terms;
};

Expr through(const Expr& e, int r, int chain, bool forward)
{
    // forward: to = R^r from + t; backward: from = R^-r (to - t).
    Expr o;
    if (forward) {
        o.rot = mod4(e.rot + r);
        const M2 R = M2::R(r);
        for (const auto& [c, M] : e.terms) o.terms.push_back({c, R * M});
        o.terms.push_back({chain, M2::I()});
    } else {
        o.rot = mod4(e.rot - r);
        const M2 R = M2::R(-r);
        for (const auto& [c, M] : e.terms) o.terms.push_back({c, R * M});
        o.terms.push_back({chain, -R});
    }
    // Terms of one chain summed.
    std::sort(o.terms.begin(), o.terms.end(), [](auto& x, auto& y) { return x.first < y.first; });
    std::vector<std::pair<int, M2>> merged;
    for (const auto& t : o.terms) {
        if (!merged.empty() && merged.back().first == t.first) merged.back().second = merged.back().second + t.second;
        else merged.push_back(t);
    }
    o.terms.clear();
    for (const auto& t : merged)
        if (!t.second.zero()) o.terms.push_back(t);
    return o;
}

// A sparse symmetric matrix (rows of (column, value), columns in order) and preconditioned conjugate gradients with
// fixed unknowns.
struct Sparse {
    size_t n = 0;
    std::vector<size_t> start;
    std::vector<int> col;
    std::vector<double> val;
    void mul(const std::vector<double>& x, std::vector<double>& y) const
    {
        y.assign(n, 0);
        for (size_t i = 0; i < n; ++i) {
            double s = 0;
            for (size_t k = start[i]; k < start[i + 1]; ++k) s += val[k] * x[size_t(col[k])];
            y[i] = s;
        }
    }
    double diag(size_t i) const
    {
        for (size_t k = start[i]; k < start[i + 1]; ++k)
            if (size_t(col[k]) == i) return val[k];
        return 0;
    }
};

// Incomplete Cholesky (no fill-in) of A on the free unknowns, as the preconditioner: A ~ L L^T. Fixed unknowns are left
// out (identity rows). A pivot that would not be positive makes it start again with the diagonal raised a little.
struct IncompleteCholesky {
    size_t n = 0;
    std::vector<size_t> start;  // row i of L: columns < i, then the diagonal last
    std::vector<int> col;
    std::vector<double> val;
    bool build(const Sparse& A, const std::vector<char>& fixed)
    {
        n = A.n;
        for (double shift = 0; shift < 1; shift = shift == 0 ? 1e-3 : shift * 4) {
            start.assign(n + 1, 0);
            col.clear();
            val.clear();
            bool ok = true;
            for (size_t i = 0; i < n && ok; ++i) {
                const size_t rowStart = col.size();
                double diag = 1;
                if (!fixed[i]) {
                    for (size_t k = A.start[i]; k < A.start[i + 1]; ++k) {
                        const size_t j = size_t(A.col[k]);
                        if (j < i && !fixed[j]) {
                            // L_ij = (A_ij - sum_{m<j} L_im L_jm) / L_jj
                            double sum = A.val[k];
                            size_t a = rowStart, b = start[j];
                            const size_t bEnd = start[j + 1] - 1;  // row j without its diagonal
                            while (a < col.size() && b < bEnd) {
                                if (col[a] == col[b]) sum -= val[a++] * val[b++];
                                else if (col[a] < col[b]) ++a;
                                else ++b;
                            }
                            col.push_back(int(j));
                            val.push_back(sum / val[bEnd]);
                        } else if (j == i) {
                            diag = A.val[k] * (1 + shift);
                        }
                    }
                    for (size_t a = rowStart; a < col.size(); ++a) diag -= val[a] * val[a];
                    if (!(diag > 1e-300)) ok = false;
                }
                col.push_back(int(i));
                val.push_back(std::sqrt(std::max(diag, 1e-300)));
                start[i + 1] = col.size();
            }
            if (ok) return true;
        }
        return false;
    }
    // z = (L L^T)^-1 r
    void apply(const std::vector<double>& r, std::vector<double>& z) const
    {
        z = r;
        for (size_t i = 0; i < n; ++i) {
            double s = z[i];
            for (size_t k = start[i]; k + 1 < start[i + 1]; ++k) s -= val[k] * z[size_t(col[k])];
            z[i] = s / val[start[i + 1] - 1];
        }
        for (size_t i = n; i-- > 0;) {
            z[i] /= val[start[i + 1] - 1];
            const double zi = z[i];
            for (size_t k = start[i]; k + 1 < start[i + 1]; ++k) z[size_t(col[k])] -= val[k] * zi;
        }
    }
};

// A x = b for the free unknowns (fixed ones keep their value in x), by conjugate gradients from x as it is, with the
// preconditioner `pre` (the diagonal when there is none). `go` is asked about ten times a second (one solve of 180 000
// unknowns takes 20 s and more, and the window must answer and Cancel work meanwhile); false ends the solve.
using Precondition = std::function<void(const std::vector<double>&, std::vector<double>&)>;
int solve(const Sparse& A, const std::vector<double>& b, const std::vector<char>& fixed, std::vector<double>& x, const Precondition& pre, int maxIt,
          double tol, const std::function<bool()>& go = {})
{
    const size_t n = A.n;
    std::vector<double> r(n), z(n), p(n), q(n), dinv(n);
    const bool useIc = bool(pre);
    for (size_t i = 0; i < n; ++i) {
        const double d = A.diag(i);
        dinv[i] = d > 1e-300 ? 1 / d : 1;
    }
    auto precondition = [&] {
        if (useIc) {
            pre(r, z);
        } else {
            for (size_t i = 0; i < n; ++i) z[i] = r[i] * dinv[i];
        }
    };
    A.mul(x, q);
    double bn = 0;
    for (size_t i = 0; i < n; ++i) {
        r[i] = fixed[i] ? 0 : b[i] - q[i];
        if (!fixed[i]) bn += b[i] * b[i];
    }
    bn = std::sqrt(std::max(bn, 1e-300));
    precondition();
    double rz = 0;
    for (size_t i = 0; i < n; ++i) {
        p[i] = z[i];
        rz += r[i] * z[i];
    }
    int it = 0;
    auto asked = std::chrono::steady_clock::now();
    for (; it < maxIt; ++it) {
        if (go)
            if (const auto now = std::chrono::steady_clock::now(); now - asked > std::chrono::milliseconds(100)) {
                asked = now;
                if (!go()) break;
            }
        double rn = 0;
        for (size_t i = 0; i < n; ++i) rn += r[i] * r[i];
        if (std::sqrt(rn) <= tol * bn) break;
        A.mul(p, q);
        double pq = 0;
        for (size_t i = 0; i < n; ++i) {
            if (fixed[i]) q[i] = 0;
            pq += p[i] * q[i];
        }
        if (std::abs(pq) < 1e-300) break;
        const double alpha = rz / pq;
        for (size_t i = 0; i < n; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * q[i];
        }
        precondition();
        double rz2 = 0;
        for (size_t i = 0; i < n; ++i) rz2 += r[i] * z[i];
        const double beta = rz2 / rz;
        rz = rz2;
        for (size_t i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
    }
    return it;
}

std::function<void()>& systemHook()
{
    thread_local std::function<void()> hook;
    return hook;
}

// The layout; `exactLines`: the lines along grid lines held exactly (else weighted, as before card 39W1).
SeamlessParam layOut(const SeamlessParamInput& in, bool exactLines, int& heldExactly)
{
    SeamlessParam out;
    auto go = [&] { return !in.go || in.go(); };
    const size_t nv = in.V.size(), nf = in.F.size();
    if (nf == 0 || in.dir.size() != nf || in.step.size() != nf) {
        out.why = "nothing to lay out";
        return out;
    }
    // ---- edges, faces' frames and crosses as angles
    std::vector<Edge> edges;
    std::unordered_map<std::uint64_t, int> edgeOf;
    edgeOf.reserve(nf * 2);
    std::vector<std::array<int, 3>> fe(nf);
    std::unordered_map<std::uint64_t, int> half;  // (from << 32 | to) -> face
    half.reserve(nf * 3);
    for (size_t f = 0; f < nf; ++f)
        for (int k = 0; k < 3; ++k) {
            const int a = in.F[f][size_t(k)], b = in.F[f][size_t((k + 1) % 3)];
            half[(std::uint64_t(unsigned(a)) << 32) | unsigned(b)] = int(f);
            auto [it, fresh] = edgeOf.emplace(ekey(a, b), int(edges.size()));
            if (fresh) {
                Edge e;
                e.a = std::min(a, b);
                e.b = std::max(a, b);
                edges.push_back(e);
            }
            Edge& e = edges[size_t(it->second)];
            if (e.n < 2) e.f[e.n] = int(f);
            ++e.n;
            fe[f][size_t(k)] = it->second;
        }
    for (auto& e : edges) {
        if (e.n != 2) continue;
        // Opposite ways in the two faces.
        const bool ab0 = half.count((std::uint64_t(unsigned(e.a)) << 32) | unsigned(e.b)) && half[(std::uint64_t(unsigned(e.a)) << 32) | unsigned(e.b)] == e.f[0];
        const bool ab1 = half.count((std::uint64_t(unsigned(e.a)) << 32) | unsigned(e.b)) && half[(std::uint64_t(unsigned(e.a)) << 32) | unsigned(e.b)] == e.f[1];
        const bool ba0 = half.count((std::uint64_t(unsigned(e.b)) << 32) | unsigned(e.a)) && half[(std::uint64_t(unsigned(e.b)) << 32) | unsigned(e.a)] == e.f[0];
        const bool ba1 = half.count((std::uint64_t(unsigned(e.b)) << 32) | unsigned(e.a)) && half[(std::uint64_t(unsigned(e.b)) << 32) | unsigned(e.a)] == e.f[1];
        e.interior = (ab0 && ba1) || (ba0 && ab1);
    }
    for (const auto& [a, b] : in.isoEdges)
        if (auto it = edgeOf.find(ekey(a, b)); it != edgeOf.end()) edges[size_t(it->second)].iso = true;

    std::vector<V3> fn(nf), e1(nf), e2(nf);
    std::vector<double> area(nf), theta(nf);
    for (size_t f = 0; f < nf; ++f) {
        const P3 &p0 = in.V[size_t(in.F[f][0])], &p1 = in.V[size_t(in.F[f][1])], &p2 = in.V[size_t(in.F[f][2])];
        const V3 c = cross(p1 - p0, p2 - p0);
        area[f] = 0.5 * c.Length();
        fn[f] = unit(c);
        e1[f] = unit(p1 - p0);
        e2[f] = cross(fn[f], e1[f]);
        theta[f] = std::atan2(dot(in.dir[f], e2[f]), dot(in.dir[f], e1[f]));
    }
    // The edge's angle in a face's frame (the edge taken from its smaller point to its larger).
    auto edgeAngle = [&](const Edge& e, int f) {
        const V3 d = in.V[size_t(e.b)] - in.V[size_t(e.a)];
        return std::atan2(dot(d, e2[size_t(f)]), dot(d, e1[size_t(f)]));
    };
    std::vector<std::array<double, 2>> edgePhi(edges.size());  // the edge's angle in f[0], f[1]
    for (size_t k = 0; k < edges.size(); ++k)
        if (edges[k].interior) edgePhi[k] = {edgeAngle(edges[k], edges[k].f[0]), edgeAngle(edges[k], edges[k].f[1])};
    // Cross g's angle seen in f's frame (across edge k).
    auto transported = [&](size_t k, int from, int /*to: the other face of k*/) {
        const int sFrom = edges[k].f[0] == from ? 0 : 1, sTo = 1 - sFrom;
        return theta[size_t(from)] - edgePhi[k][size_t(sFrom)] + edgePhi[k][size_t(sTo)];
    };
    const double Q = ON_PI / 2;

    // ---- the crosses smoothed a little (as four-fold directions: angle times four)
    const bool anyFixed = !in.dirFixed.empty();
    for (int sweep = 0; sweep < in.fieldSweeps; ++sweep) {
        for (size_t f = 0; f < nf; ++f) {
            if (anyFixed && in.dirFixed[f]) continue;
            double cx = std::cos(4 * theta[f]) * area[f], cy = std::sin(4 * theta[f]) * area[f];
            for (int k = 0; k < 3; ++k) {
                const size_t e = size_t(fe[f][size_t(k)]);
                if (!edges[e].interior) continue;
                const int g = edges[e].f[0] == int(f) ? edges[e].f[1] : edges[e].f[0];
                const double t = transported(e, g, int(f));
                cx += std::cos(4 * t) * area[size_t(g)];
                cy += std::sin(4 * t) * area[size_t(g)];
            }
            if (cx * cx + cy * cy > 1e-300) theta[f] = std::atan2(cy, cx) / 4;
        }
        if (!go()) return out;
    }

    // ---- a spanning tree of the faces; the crosses turned to agree along it
    std::vector<int> comp(nf, -1);
    std::vector<int> compSeed;
    for (size_t s = 0; s < nf; ++s) {
        if (comp[s] >= 0) continue;
        const int c = int(compSeed.size());
        compSeed.push_back(int(s));
        std::vector<int> queue{int(s)};
        comp[s] = c;
        for (size_t qi = 0; qi < queue.size(); ++qi) {
            const int f = queue[qi];
            for (int k = 0; k < 3; ++k) {
                const size_t e = size_t(fe[size_t(f)][size_t(k)]);
                if (!edges[e].interior) continue;
                const int g = edges[e].f[0] == f ? edges[e].f[1] : edges[e].f[0];
                if (comp[size_t(g)] >= 0) continue;
                const double t = transported(e, g, f);
                theta[size_t(g)] -= std::round((t - theta[size_t(f)]) / Q) * Q;
                comp[size_t(g)] = c;
                edges[e].tree = true;
                queue.push_back(g);
            }
        }
    }
    for (size_t k = 0; k < edges.size(); ++k) {
        Edge& e = edges[k];
        if (!e.interior) continue;
        const double t = transported(k, e.f[1], e.f[0]);
        e.r = e.tree ? 0 : mod4(int(std::lround((t - theta[size_t(e.f[0])]) / Q)));
    }

    // ---- points: open or not, and the turning points of the field (the quarter turns round them not adding up)
    std::vector<std::vector<int>> vfaces(nv);
    for (size_t f = 0; f < nf; ++f)
        for (int v : in.F[f]) vfaces[size_t(v)].push_back(int(f));
    std::vector<char> open(nv, 0), singular(nv, 0);
    for (const auto& e : edges)
        if (!e.interior) open[size_t(e.a)] = open[size_t(e.b)] = 1;
    for (size_t v = 0; v < nv; ++v) {
        if (open[v] || vfaces[v].empty()) continue;
        int f = vfaces[v][0], sum = 0;
        size_t seen = 0;
        do {
            const auto& F = in.F[size_t(f)];
            const int k = F[0] == int(v) ? 0 : F[1] == int(v) ? 1 : 2;
            const int w = F[size_t((k + 2) % 3)];
            const size_t e = size_t(edgeOf[ekey(int(v), w)]);
            const int g = edges[e].f[0] == f ? edges[e].f[1] : edges[e].f[0];
            sum += edges[e].f[0] == f ? edges[e].r : -edges[e].r;
            f = g;
            ++seen;
        } while (f != vfaces[v][0] && seen <= vfaces[v].size());
        if (seen != vfaces[v].size()) {
            open[v] = 1;  // two fans meet here
            continue;
        }
        if (mod4(sum) != 0) singular[v] = 1;
    }
    for (size_t v = 0; v < nv; ++v) out.singularities += singular[v];

    // ---- the cut: edges the tree does not cross, leaves taken off (but not at turning points or open edges)
    std::vector<int> cutDeg(nv, 0);
    for (auto& e : edges)
        if (e.interior && !e.tree) {
            e.cut = true;
            ++cutDeg[size_t(e.a)];
            ++cutDeg[size_t(e.b)];
        }
    {
        std::vector<std::vector<int>> vcut(nv);
        for (size_t k = 0; k < edges.size(); ++k)
            if (edges[k].cut) {
                vcut[size_t(edges[k].a)].push_back(int(k));
                vcut[size_t(edges[k].b)].push_back(int(k));
            }
        std::vector<int> stack;
        for (size_t v = 0; v < nv; ++v)
            if (cutDeg[v] == 1 && !singular[v] && !open[v]) stack.push_back(int(v));
        while (!stack.empty()) {
            const int v = stack.back();
            stack.pop_back();
            if (cutDeg[size_t(v)] != 1 || singular[size_t(v)] || open[size_t(v)]) continue;
            for (int k : vcut[size_t(v)]) {
                Edge& e = edges[size_t(k)];
                if (!e.cut) continue;
                e.cut = false;
                --cutDeg[size_t(e.a)];
                --cutDeg[size_t(e.b)];
                const int w = e.a == v ? e.b : e.a;
                if (cutDeg[size_t(w)] == 1 && !singular[size_t(w)] && !open[size_t(w)]) stack.push_back(w);
                break;
            }
        }
    }
    for (const auto& e : edges) out.cutEdges += e.cut;

    // ---- copies of the points: the pieces of each fan between cuts
    auto cornerOf = [&](int f, int v) {
        const auto& F = in.F[size_t(f)];
        return 3 * f + (F[0] == v ? 0 : F[1] == v ? 1 : 2);
    };
    UF cu(3 * nf);
    for (const auto& e : edges) {
        if (!e.interior || e.cut) continue;
        cu.join(cornerOf(e.f[0], e.a), cornerOf(e.f[1], e.a));
        cu.join(cornerOf(e.f[0], e.b), cornerOf(e.f[1], e.b));
    }
    std::vector<int> copyOf(3 * nf), rootCopy(nv, -1), copyVertex;
    {
        std::vector<int> id(3 * nf, -1);
        for (size_t c = 0; c < 3 * nf; ++c) {
            const int r = cu.find(int(c));
            if (id[size_t(r)] < 0) {
                id[size_t(r)] = int(copyVertex.size());
                copyVertex.push_back(in.F[c / 3][c % 3]);
            }
            copyOf[c] = id[size_t(r)];
            const int v = in.F[c / 3][c % 3];
            if (rootCopy[size_t(v)] < 0) rootCopy[size_t(v)] = copyOf[c];
        }
    }
    const size_t ncopies = copyVertex.size();

    // ---- runs of the cut between nodes (open points, turning points, branchings); one step and quarter turn each
    struct Eq {
        int from, to, r, chain;
    };
    std::vector<std::vector<Eq>> eqs(nv);
    int chains = 0;
    std::vector<int> chainRot;  // each run's quarter turns
    {
        std::vector<std::vector<int>> vcut(nv);
        for (size_t k = 0; k < edges.size(); ++k)
            if (edges[k].cut) {
                vcut[size_t(edges[k].a)].push_back(int(k));
                vcut[size_t(edges[k].b)].push_back(int(k));
            }
        std::vector<char> done(edges.size(), 0);
        auto isNode = [&](int v) { return open[size_t(v)] || singular[size_t(v)] || vcut[size_t(v)].size() != 2; };
        // The faces left and right of the cut edge k walked from x, and the quarter turns from left to right.
        auto sides = [&](size_t k, int x, int& L, int& Rt, int& r) {
            const Edge& e = edges[k];
            const int y = e.a == x ? e.b : e.a;
            auto it = half.find((std::uint64_t(unsigned(x)) << 32) | unsigned(y));
            L = it != half.end() ? it->second : e.f[0];
            Rt = L == e.f[0] ? e.f[1] : e.f[0];
            r = L == e.f[0] ? e.r : mod4(-e.r);
        };
        auto walk = [&](int x, int k) {
            int L, Rt, r;
            sides(size_t(k), x, L, Rt, r);
            int chainR = r, chain = chains++;
            chainRot.push_back(chainR);
            while (true) {
                done[size_t(k)] = 1;
                const Edge& e = edges[size_t(k)];
                const int y = e.a == x ? e.b : e.a;
                for (int p : {x, y}) eqs[size_t(p)].push_back({copyOf[size_t(cornerOf(L, p))], copyOf[size_t(cornerOf(Rt, p))], chainR, chain});
                if (isNode(y)) break;
                int next = -1;
                for (int k2 : vcut[size_t(y)])
                    if (!done[size_t(k2)]) next = k2;
                if (next < 0) break;
                x = y;
                k = next;
                sides(size_t(k), x, L, Rt, r);
                if (r != chainR) {
                    chainR = r;
                    chain = chains++;
                    chainRot.push_back(chainR);
                }
            }
        };
        for (size_t v = 0; v < nv; ++v)
            if (isNode(int(v)))
                for (int k : vcut[v])
                    if (!done[size_t(k)]) walk(int(v), k);
        for (size_t k = 0; k < edges.size(); ++k)
            if (edges[k].cut && !done[k]) walk(edges[k].a, int(k));
    }
    out.chains = chains;

    // ---- every copy as an expression in its point's root and the runs' steps; what does not close becomes a row
    const size_t nodes = nv + size_t(chains);
    const size_t ndof = 2 * nodes;
    std::vector<Expr> expr(ncopies);
    std::vector<char> known(ncopies, 0);
    struct Row {
        std::vector<std::pair<int, double>> c;  // (unknown, coefficient)
        double target = 0, weight = 1;
    };
    std::vector<Row> rows;
    auto addMatRows = [&](const std::vector<std::pair<int, M2>>& blocks, double w) {
        Row r0, r1;
        r0.weight = r1.weight = w;
        for (const auto& [node, M] : blocks) {
            if (M.a != 0) r0.c.push_back({2 * node, M.a});
            if (M.b != 0) r0.c.push_back({2 * node + 1, M.b});
            if (M.c != 0) r1.c.push_back({2 * node, M.c});
            if (M.d != 0) r1.c.push_back({2 * node + 1, M.d});
        }
        if (!r0.c.empty()) rows.push_back(r0);
        if (!r1.c.empty()) rows.push_back(r1);
    };
    const double wCycle = 20;
    for (size_t v = 0; v < nv; ++v) {
        const int root = rootCopy[v];
        if (root < 0) continue;
        known[size_t(root)] = 1;
        expr[size_t(root)] = Expr{};
        auto& E = eqs[v];
        // Duplicates out.
        std::sort(E.begin(), E.end(), [](const Eq& x, const Eq& y) { return std::tie(x.from, x.to, x.chain) < std::tie(y.from, y.to, y.chain); });
        E.erase(std::unique(E.begin(), E.end(), [](const Eq& x, const Eq& y) { return x.from == y.from && x.to == y.to && x.chain == y.chain; }), E.end());
        std::vector<char> used(E.size(), 0);
        for (bool grew = true; grew;) {
            grew = false;
            for (size_t k = 0; k < E.size(); ++k) {
                if (used[k]) continue;
                const Eq& q = E[k];
                if (known[size_t(q.from)] && !known[size_t(q.to)]) {
                    expr[size_t(q.to)] = through(expr[size_t(q.from)], q.r, q.chain + int(nv), true);
                    known[size_t(q.to)] = used[k] = 1;
                    grew = true;
                } else if (known[size_t(q.to)] && !known[size_t(q.from)]) {
                    expr[size_t(q.from)] = through(expr[size_t(q.to)], q.r, q.chain + int(nv), false);
                    known[size_t(q.from)] = used[k] = 1;
                    grew = true;
                }
            }
        }
        for (size_t k = 0; k < E.size(); ++k) {
            if (used[k]) continue;
            const Eq& q = E[k];
            if (!known[size_t(q.from)] || !known[size_t(q.to)]) continue;
            // E_to - R^r E_from - t = 0
            const Expr& a = expr[size_t(q.from)];
            const Expr& b = expr[size_t(q.to)];
            std::vector<std::pair<int, M2>> blocks;
            blocks.push_back({int(v), M2::R(b.rot) - M2::R(q.r + a.rot)});
            for (const auto& t : b.terms) blocks.push_back(t);
            for (const auto& [c, M] : a.terms) blocks.push_back({c, -(M2::R(q.r) * M)});
            blocks.push_back({q.chain + int(nv), -M2::I()});
            std::sort(blocks.begin(), blocks.end(), [](auto& x, auto& y) { return x.first < y.first; });
            std::vector<std::pair<int, M2>> merged;
            for (const auto& t : blocks) {
                if (!merged.empty() && merged.back().first == t.first) merged.back().second = merged.back().second + t.second;
                else merged.push_back(t);
            }
            std::vector<std::pair<int, M2>> nz;
            for (const auto& t : merged)
                if (!t.second.zero()) nz.push_back(t);
            if (!nz.empty()) addMatRows(nz, wCycle);
        }
    }
    // Copies no equation reached (should not happen): their own roots.
    auto blocksOf = [&](int copy) {
        std::vector<std::pair<int, M2>> b;
        const Expr& e = expr[size_t(copy)];
        b.push_back({copyVertex[size_t(copy)], M2::R(e.rot)});
        for (const auto& t : e.terms) b.push_back(t);
        return b;
    };
    if (!go()) return out;

    // ---- lines along grid lines: the coordinate across them the same along each edge. Card 39W1: held exactly, by
    // solving each such row for one of its unknowns (below), not by a heavy weight (which made the system stiff and
    // the solving slow); a row that cannot be solved that way stays a weighted row as before.
    auto faceX = [&](size_t f) { return e1[f] * std::cos(theta[f]) + e2[f] * std::sin(theta[f]); };
    const double wIso = 1000;
    std::vector<Row> isoRows;
    std::vector<char> isoOpen;  // the row comes from an open edge
    std::vector<int> isoCoord(edges.size(), -1);
    for (size_t k = 0; k < edges.size(); ++k) {
        const Edge& e = edges[k];
        if (!e.iso || e.f[0] < 0) continue;
        const size_t f = size_t(e.f[0]);
        const V3 d = in.V[size_t(e.b)] - in.V[size_t(e.a)];
        const V3 X = faceX(f), Y = cross(fn[f], X);
        const int coord = std::abs(dot(d, X)) >= std::abs(dot(d, Y)) ? 1 : 0;  // along u: v stays
        isoCoord[k] = coord;
        const auto A = blocksOf(copyOf[size_t(cornerOf(int(f), e.a))]);
        const auto B = blocksOf(copyOf[size_t(cornerOf(int(f), e.b))]);
        Row row;
        row.weight = wIso;
        for (const auto& [node, M] : A) {
            const double x = coord == 0 ? M.a : M.c, y = coord == 0 ? M.b : M.d;
            if (x != 0) row.c.push_back({2 * node, x});
            if (y != 0) row.c.push_back({2 * node + 1, y});
        }
        for (const auto& [node, M] : B) {
            const double x = coord == 0 ? M.a : M.c, y = coord == 0 ? M.b : M.d;
            if (x != 0) row.c.push_back({2 * node, -x});
            if (y != 0) row.c.push_back({2 * node + 1, -y});
        }
        if (!row.c.empty()) {
            isoRows.push_back(std::move(row));
            isoOpen.push_back(!e.interior);
        }
    }

    // ---- the whole-number unknowns
    std::vector<char> isInt(ndof, 0);
    for (size_t c = 0; c < size_t(chains); ++c) isInt[2 * (nv + c)] = isInt[2 * (nv + c) + 1] = 1;
    for (size_t v = 0; v < nv; ++v)
        if (singular[v] || (!in.gridPoint.empty() && in.gridPoint[v])) isInt[2 * v] = isInt[2 * v + 1] = 1;
    {
        // One per line (iso edges joined through points that are not grid points), at a point whose root copy is in
        // the line's first face.
        UF lu(edges.size());
        std::vector<int> lastIso(nv, -1);
        for (size_t k = 0; k < edges.size(); ++k) {
            if (isoCoord[k] < 0) continue;
            for (int p : {edges[k].a, edges[k].b}) {
                if (!in.gridPoint.empty() && in.gridPoint[size_t(p)]) continue;
                if (lastIso[size_t(p)] >= 0) lu.join(lastIso[size_t(p)], int(k));
                lastIso[size_t(p)] = int(k);
            }
        }
        // Each line's unknown: the first of its edges with an end whose root copy lies in the edge's first face.
        std::vector<char> lineDone(edges.size(), 0);
        for (size_t k = 0; k < edges.size(); ++k) {
            if (isoCoord[k] < 0) continue;
            const int l = lu.find(int(k));
            if (lineDone[size_t(l)]) continue;
            const Edge& e = edges[k];
            for (int p : {e.a, e.b})
                if (copyOf[size_t(cornerOf(e.f[0], p))] == rootCopy[size_t(p)]) {
                    isInt[2 * size_t(p) + size_t(isoCoord[k])] = 1;
                    lineDone[size_t(l)] = 1;
                    break;
                }
        }
        int missed = 0;
        for (size_t k = 0; k < edges.size(); ++k)
            if (isoCoord[k] >= 0 && lu.find(int(k)) == int(k) && !lineDone[k]) ++missed;
        if (std::getenv("DNURBS_QUADREMESH_DEBUG") && missed) std::fprintf(stderr, "  %d lines without a whole-number unknown\n", missed);
    }
    // One point per piece of surface pinned at (0, 0): a turning point or corner when it has one.
    std::vector<char> pinned(ndof, 0);
    {
        std::vector<int> pin(compSeed.size(), -1);
        for (size_t f = 0; f < nf; ++f)
            for (int v : in.F[f]) {
                int& p = pin[size_t(comp[f])];
                if (p < 0 || (isInt[2 * size_t(v)] && !isInt[2 * size_t(p)])) p = v;
            }
        for (int p : pin)
            if (p >= 0) pinned[2 * size_t(p)] = pinned[2 * size_t(p) + 1] = 1;
    }
    if (!go()) return out;

    // ---- card 39W1: the lines along grid lines held exactly. Each row (a sum of unknowns that must be 0) is solved
    // for one of its unknowns, which then stands for a sum of the others everywhere (Gaussian elimination of the
    // constraints, kept fully substituted). The one solved for is never a whole-number unknown, so the whole numbers
    // stay free to be rounded. A row left with whole-number unknowns only (a line meeting a sharp corner, two lines
    // joined) stays weighted as before: held exactly, those rounded the whole numbers differently (an open patch's
    // staircase edge got 12 poles more at 8000 quads). Pinned unknowns are 0 and drop out.
    using Lin = std::vector<std::pair<int, double>>;
    std::vector<int> elimAt(ndof, -1);  // the unknown's sum in elimExpr, or -1
    std::vector<Lin> elimExpr;
    std::vector<std::vector<int>> users(ndof);  // the eliminated unknowns whose sums hold this one
    auto merge = [](Lin& l) {
        std::sort(l.begin(), l.end(), [](const auto& p, const auto& q) { return p.first < q.first; });
        size_t w = 0;
        for (size_t k = 0; k < l.size();) {
            const int i = l[k].first;
            double c = 0;
            while (k < l.size() && l[k].first == i) c += l[k++].second;
            if (std::abs(c) > 1e-12) l[w++] = {i, c};
        }
        l.resize(w);
    };
    auto reduceLin = [&](const Lin& src) {
        Lin o;
        for (const auto& [i, c] : src) {
            if (pinned[size_t(i)]) continue;
            if (elimAt[size_t(i)] >= 0)
                for (const auto& [j, d] : elimExpr[size_t(elimAt[size_t(i)])]) o.push_back({j, c * d});
            else
                o.push_back({i, c});
        }
        merge(o);
        return o;
    };
    heldExactly = 0;
    const bool exactOpen = std::getenv("DNURBS_QUADREMESH_EXACTOPEN") != nullptr;
    for (size_t ir = 0; ir < isoRows.size(); ++ir) {
        const Row& row = isoRows[ir];
        // Open edges stay weighted: held exactly, an open patch's staircase edge rounded differently (4 poles more at
        // 8000 quads, where the weighted way has none). DNURBS_QUADREMESH_EXACTOPEN holds them exactly too.
        if (!exactLines || (isoOpen[ir] && !exactOpen)) {
            rows.push_back(row);
            continue;
        }
        const Lin r = reduceLin(row.c);
        if (r.empty()) continue;  // already holds
        int p = -1;
        auto better = [&](int k) {
            if (p < 0) return true;
            const size_t a = users[size_t(r[size_t(k)].first)].size(), b = users[size_t(r[size_t(p)].first)].size();
            return a != b ? a < b : std::abs(r[size_t(k)].second) > std::abs(r[size_t(p)].second);
        };
        for (size_t k = 0; k < r.size(); ++k)
            if (!isInt[size_t(r[k].first)] && better(int(k))) p = int(k);
        if (p < 0) {
            rows.push_back(row);  // whole-number unknowns only: stays a weighted row
            continue;
        }
        const int pv = r[size_t(p)].first;
        const double cp = r[size_t(p)].second;
        Lin e;
        e.reserve(r.size() - 1);
        for (size_t k = 0; k < r.size(); ++k)
            if (int(k) != p) e.push_back({r[k].first, -r[k].second / cp});
        // Into the sums that hold pv.
        for (int u : users[size_t(pv)]) {
            Lin& eu = elimExpr[size_t(elimAt[size_t(u)])];
            double a = 0;
            for (const auto& [j, d] : eu)
                if (j == pv) a += d;
            if (a == 0) continue;
            for (const auto& [j, d] : e) {
                bool had = false;
                for (const auto& t : eu) had = had || t.first == j;
                if (!had) users[size_t(j)].push_back(u);
                eu.push_back({j, a * d});
            }
            eu.push_back({pv, -a});
            merge(eu);
        }
        std::vector<int>().swap(users[size_t(pv)]);
        elimAt[size_t(pv)] = int(elimExpr.size());
        for (const auto& [j, d] : e) users[size_t(j)].push_back(pv);
        elimExpr.push_back(std::move(e));
        ++heldExactly;
    }
    std::vector<std::vector<int>>().swap(users);

    // No line held exactly (no hard edges, or only open ones): the system is set up and summed exactly as before card
    // 39W1 (every unknown kept, the pinned ones fixed, the products listed and sorted), so the result is the same to
    // the last bit. On meshes where the solve does not converge (CAD meshes) a mere change in the order of the sums
    // changed the rounding and the result (39W1 benchmark: an open patch got a pole, a box with a hole 90 more).
    const bool legacy = heldExactly == 0;
    // The unknowns left (free), numbered afresh; every unknown as a sum of them.
    std::vector<int> red(ndof, -1), orig;
    for (size_t i = 0; i < ndof; ++i)
        if (legacy || (!pinned[i] && elimAt[i] < 0)) {
            red[i] = int(orig.size());
            orig.push_back(int(i));
        }
    const size_t nr = orig.size();
    auto dofLin = [&](size_t i, double c, Lin& o) {
        if (legacy) {
            o.push_back({red[i], c});
            return;
        }
        if (pinned[i]) return;
        if (elimAt[i] >= 0) {
            for (const auto& [j, d] : elimExpr[size_t(elimAt[i])]) o.push_back({red[size_t(j)], c * d});
        } else {
            o.push_back({red[i], c});
        }
    };
    // Each copy's (u, v) as sums of the free unknowns: (unknown, coefficient in u, coefficient in v).
    struct Term {
        int j;
        double cu, cv;
    };
    std::vector<size_t> copyStart(ncopies + 1, 0);
    std::vector<Term> copyTerms;
    copyTerms.reserve(ncopies * 3);
    {
        Lin lu, lv;
        std::vector<Term> t;
        for (size_t c = 0; c < ncopies; ++c) {
            lu.clear();
            lv.clear();
            for (const auto& [m, M] : blocksOf(int(c))) {
                if (M.a != 0) dofLin(2 * size_t(m), M.a, lu);
                if (M.b != 0) dofLin(2 * size_t(m) + 1, M.b, lu);
                if (M.c != 0) dofLin(2 * size_t(m), M.c, lv);
                if (M.d != 0) dofLin(2 * size_t(m) + 1, M.d, lv);
            }
            t.clear();
            for (const auto& [j, d] : lu) t.push_back({j, d, 0});
            for (const auto& [j, d] : lv) t.push_back({j, 0, d});
            std::sort(t.begin(), t.end(), [](const Term& a, const Term& b) { return a.j < b.j; });
            for (size_t k = 0; k < t.size();) {
                Term s{t[k].j, 0, 0};
                while (k < t.size() && t[k].j == s.j) {
                    s.cu += t[k].cu;
                    s.cv += t[k].cv;
                    ++k;
                }
                if (std::abs(s.cu) + std::abs(s.cv) > 1e-12) copyTerms.push_back(s);
            }
            copyStart[c + 1] = copyTerms.size();
        }
    }
    // Weighted rows (the closing of the turns round each point, and any line not held exactly) as sums of the free
    // unknowns.
    std::vector<Lin> softRows(rows.size());
    for (size_t k = 0; k < rows.size(); ++k) {
        for (const auto& [i, c] : rows[k].c) dofLin(size_t(i), c, softRows[k]);
        merge(softRows[k]);
    }
    if (!go()) return out;

    // ---- the least squares: the slope of (u, v) on each triangle the cross over the step wanted. Card 39W1: the
    // matrix is laid out row by row straight away (which unknowns meet which), then filled; no list of all the
    // products sorted first.
    Sparse A;
    std::vector<double> rhs(nr, 0);
    if (legacy) {
        std::vector<std::tuple<int, int, double>> trip;
        trip.reserve(nf * 9 * 4 + rows.size() * 4);
        for (size_t f = 0; f < nf; ++f) {
            if (area[f] <= 1e-300) continue;
            const auto& F = in.F[f];
            V3 grad[3];
            for (int k = 0; k < 3; ++k) {
                const V3 opp = in.V[size_t(F[size_t((k + 2) % 3)])] - in.V[size_t(F[size_t((k + 1) % 3)])];
                grad[k] = cross(fn[f], opp) / (2 * area[f]);
            }
            const V3 X = faceX(f) / in.step[f], Y = cross(fn[f], faceX(f)) / in.step[f];
            std::vector<std::pair<int, M2>> B[3];
            for (int k = 0; k < 3; ++k) B[k] = blocksOf(copyOf[3 * f + size_t(k)]);
            for (int k = 0; k < 3; ++k) {
                const double gu = area[f] * dot(grad[k], X), gv = area[f] * dot(grad[k], Y);
                for (const auto& [m, Mm] : B[k]) {
                    rhs[2 * size_t(m)] += Mm.a * gu + Mm.c * gv;
                    rhs[2 * size_t(m) + 1] += Mm.b * gu + Mm.d * gv;
                }
                for (int l = 0; l < 3; ++l) {
                    const double h = area[f] * dot(grad[k], grad[l]);
                    for (const auto& [m, Mm] : B[k])
                        for (const auto& [n, Mn] : B[l]) {
                            const M2 H = Mm.T() * Mn;
                            trip.emplace_back(2 * m, 2 * n, h * H.a);
                            trip.emplace_back(2 * m, 2 * n + 1, h * H.b);
                            trip.emplace_back(2 * m + 1, 2 * n, h * H.c);
                            trip.emplace_back(2 * m + 1, 2 * n + 1, h * H.d);
                        }
                }
            }
        }
        for (const auto& row : rows)
            for (const auto& [i, ci] : row.c) {
                rhs[size_t(i)] += row.weight * ci * row.target;
                for (const auto& [j, cj] : row.c) trip.emplace_back(i, j, row.weight * ci * cj);
            }
        for (size_t i = 0; i < ndof; ++i) trip.emplace_back(int(i), int(i), 1e-9);
        std::sort(trip.begin(), trip.end(), [](auto& x, auto& y) {
            return std::get<0>(x) != std::get<0>(y) ? std::get<0>(x) < std::get<0>(y) : std::get<1>(x) < std::get<1>(y);
        });
        A.n = ndof;
        A.start.assign(ndof + 1, 0);
        for (size_t k = 0; k < trip.size();) {
            const int i = std::get<0>(trip[k]), j = std::get<1>(trip[k]);
            double v = 0;
            while (k < trip.size() && std::get<0>(trip[k]) == i && std::get<1>(trip[k]) == j) v += std::get<2>(trip[k++]);
            A.col.push_back(j);
            A.val.push_back(v);
            ++A.start[size_t(i) + 1];
        }
        for (size_t i = 0; i < ndof; ++i) A.start[i + 1] += A.start[i];
    } else {
        std::vector<std::uint64_t> pairs;
        pairs.reserve(nf * 36 + nr);
        std::vector<int> js;
        for (size_t f = 0; f < nf; ++f) {
            if (area[f] <= 1e-300) continue;
            js.clear();
            for (int k = 0; k < 3; ++k)
                for (size_t t = copyStart[size_t(copyOf[3 * f + size_t(k)])]; t < copyStart[size_t(copyOf[3 * f + size_t(k)]) + 1]; ++t) js.push_back(copyTerms[t].j);
            std::sort(js.begin(), js.end());
            js.erase(std::unique(js.begin(), js.end()), js.end());
            for (int a : js)
                for (int b : js) pairs.push_back((std::uint64_t(unsigned(a)) << 32) | unsigned(b));
        }
        for (const auto& l : softRows)
            for (const auto& [a, ca] : l)
                for (const auto& [b, cb] : l) pairs.push_back((std::uint64_t(unsigned(a)) << 32) | unsigned(b));
        for (size_t i = 0; i < nr; ++i) pairs.push_back((std::uint64_t(i) << 32) | i);
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        A.n = nr;
        A.start.assign(nr + 1, 0);
        A.col.resize(pairs.size());
        A.val.assign(pairs.size(), 0);
        for (size_t k = 0; k < pairs.size(); ++k) {
            A.col[k] = int(pairs[k] & 0xffffffffu);
            ++A.start[size_t(pairs[k] >> 32) + 1];
        }
        std::vector<std::uint64_t>().swap(pairs);
        for (size_t i = 0; i < nr; ++i) A.start[i + 1] += A.start[i];
    }
    auto addAt = [&](int i, int j, double v) {
        const auto b = A.col.begin() + std::ptrdiff_t(A.start[size_t(i)]), e = A.col.begin() + std::ptrdiff_t(A.start[size_t(i) + 1]);
        A.val[size_t(std::lower_bound(b, e, j) - A.col.begin())] += v;
    };
    for (size_t f = 0; f < nf && !legacy; ++f) {
        if (area[f] <= 1e-300) continue;
        const auto& F = in.F[f];
        V3 grad[3];
        for (int k = 0; k < 3; ++k) {
            const V3 opp = in.V[size_t(F[size_t((k + 2) % 3)])] - in.V[size_t(F[size_t((k + 1) % 3)])];
            grad[k] = cross(fn[f], opp) / (2 * area[f]);
        }
        const V3 X = faceX(f) / in.step[f], Y = cross(fn[f], faceX(f)) / in.step[f];
        size_t s[3], t[3];
        for (int k = 0; k < 3; ++k) {
            s[k] = copyStart[size_t(copyOf[3 * f + size_t(k)])];
            t[k] = copyStart[size_t(copyOf[3 * f + size_t(k)]) + 1];
        }
        for (int k = 0; k < 3; ++k) {
            const double gu = area[f] * dot(grad[k], X), gv = area[f] * dot(grad[k], Y);
            for (size_t a = s[k]; a < t[k]; ++a) rhs[size_t(copyTerms[a].j)] += copyTerms[a].cu * gu + copyTerms[a].cv * gv;
            for (int l = 0; l < 3; ++l) {
                const double h = area[f] * dot(grad[k], grad[l]);
                for (size_t a = s[k]; a < t[k]; ++a)
                    for (size_t b = s[l]; b < t[l]; ++b)
                        addAt(copyTerms[a].j, copyTerms[b].j, h * (copyTerms[a].cu * copyTerms[b].cu + copyTerms[a].cv * copyTerms[b].cv));
            }
        }
    }
    for (size_t k = 0; k < rows.size() && !legacy; ++k) {
        const double w = rows[k].weight;
        for (const auto& [i, ci] : softRows[k]) {
            rhs[size_t(i)] += w * ci * rows[k].target;
            for (const auto& [j, cj] : softRows[k]) addAt(i, j, w * ci * cj);
        }
    }
    std::vector<Lin>().swap(softRows);
    // A tiny pull towards zero keeps unknowns no triangle touches defined.
    for (size_t i = 0; i < nr && !legacy; ++i) addAt(int(i), int(i), 1e-9);
    if (!go()) return out;

    // ---- solve, then round the whole-number unknowns a few at a time (nearest to whole first), solving again. Each
    // round goes on from the solution before (warm start); the incomplete factor is made again on the unknowns still
    // free each round (card 39W1 tried keeping one factor for all rounds and stopping rounds early once the unknowns
    // still to round had settled: faster on CAD meshes, but rounds that had not converged stopped elsewhere, the
    // rounding went another way and three benchmark results came out worse; so the rounds solve as before).
    const bool dbg = std::getenv("DNURBS_QUADREMESH_DEBUG") != nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<char> fixed(nr, 0);
    std::vector<double> y(nr, 0);
    if (legacy) fixed = pinned;
    auto solveNow = [&](int maxIt, double tol) {
        IncompleteCholesky ic;
        const bool useIc = ic.build(A, fixed);
        const Precondition pre = useIc ? Precondition([&](const std::vector<double>& r, std::vector<double>& z) {
            ic.apply(r, z);
            for (size_t i = 0; i < nr; ++i)
                if (fixed[i]) z[i] = 0;
        })
                                       : Precondition();
        return solve(A, rhs, fixed, y, pre, maxIt, tol, go);
    };
    std::vector<int> pending;
    for (size_t j = 0; j < nr; ++j)
        if (isInt[size_t(orig[j])] && !fixed[j]) pending.push_back(int(j));
    if (const char* dump = std::getenv("DNURBS_QUADREMESH_DUMP"); dump && *dump) {
        // The system written out, to try solvers on it apart: <dump>.<n>.bin (n, nnz, start, col, val, rhs, whole-number flags).
        static std::atomic<int> dumps{0};
        const std::string path = std::string(dump) + "." + std::to_string(dumps++) + ".bin";
        if (FILE* f = std::fopen(path.c_str(), "wb")) {
            const std::uint64_t n64 = nr, nnz64 = A.col.size();
            std::fwrite(&n64, 8, 1, f);
            std::fwrite(&nnz64, 8, 1, f);
            std::vector<std::uint64_t> st(A.start.begin(), A.start.end());
            std::fwrite(st.data(), 8, st.size(), f);
            std::fwrite(A.col.data(), 4, A.col.size(), f);
            std::fwrite(A.val.data(), 8, A.val.size(), f);
            std::fwrite(rhs.data(), 8, nr, f);
            std::vector<char> flag(nr, 0);
            for (int j : pending) flag[size_t(j)] = 1;
            std::fwrite(flag.data(), 1, nr, f);
            std::fclose(f);
            std::fprintf(stderr, "  system written to %s (%zu unknowns, %zu entries, %zu whole numbers)\n", path.c_str(), nr, A.col.size(), pending.size());
        }
    }
    // 2026-12-24 (the user: 174,574 faces to 20,000 quads within 60 s; this solving was 26 s of a layout's 42): solved
    // directly. The whole-number unknowns (and those held from the start) are kept out of a sparse Cholesky
    // factorization made once (SparseSchur.h); each round is then a small dense solve for the whole numbers still
    // free, and every other unknown follows once at the end. Exact each round, where the iteration stopped a round
    // at 1e-4. A system whose factor would take more than in.directBytes, or one that is not positive definite to
    // the factorization, is solved by iteration as before; DNURBS_QUADREMESH_CG asks for that.
    SparseSchurSolver direct;
    bool useDirect = false;
    std::vector<int> lateAt;
    std::vector<char> lateHeld;
    std::vector<double> lateValue;
    // Not when the whole numbers are many beside the unknowns (the voxel copy of a part with hard edges: 3,753 of
    // 13,360): the small dense solve is then the large part (its work grows with their number cubed, 12 s there where
    // the iteration took 5 s). Taken when that dense work, about 0.57 k^3 multiplications at 2.5e9 a second, is under
    // what the iteration takes at the least, about 1.6e-7 n^1.5 seconds (both measured on the bust and that part).
    // DNURBS_QUADREMESH_CG asks for the iteration, DNURBS_QUADREMESH_DIRECT for the direct way whatever the count.
    std::vector<char> late(nr, 0);
    size_t lateCount = 0;
    for (size_t j = 0; j < nr; ++j) {
        late[j] = fixed[j] || isInt[size_t(orig[j])];
        lateCount += late[j] ? 1 : 0;
    }
    const double denseSeconds = 0.57 * double(lateCount) * double(lateCount) * double(lateCount) / 2.5e9;
    const double iterationSeconds = 1.6e-7 * std::pow(double(nr), 1.5);
    const bool tryDirect = !std::getenv("DNURBS_QUADREMESH_CG") && (denseSeconds < iterationSeconds || std::getenv("DNURBS_QUADREMESH_DIRECT"));
    if (dbg && !tryDirect)
        std::fprintf(stderr, "  solved by iteration: %zu whole numbers of %zu unknowns (dense work about %.2g s against %.2g s)\n", lateCount, nr, denseSeconds, iterationSeconds);
    if (tryDirect) {
        const auto made = direct.factor(nr, A.start.data(), A.col.data(), A.val.data(), late, in.directBytes ? in.directBytes : size_t(512) << 20, go);
        if (made == SparseSchurSolver::Result::Stopped) return out;
        if (made == SparseSchurSolver::Result::Ok) {
            direct.reduce(rhs);
            const size_t nl = direct.lateCount();
            lateAt.assign(nr, -1);
            lateHeld.assign(nl, 0);
            lateValue.assign(nl, 0);
            for (size_t i = 0; i < nl; ++i) {
                const size_t j = size_t(direct.lateUnknown(i));
                lateAt[j] = int(i);
                lateHeld[i] = fixed[j];
                lateValue[i] = y[j];
            }
            useDirect = direct.solveLate(lateHeld, lateValue);
            if (useDirect)
                for (int j : pending) y[size_t(j)] = lateValue[size_t(lateAt[size_t(j)])];
        }
        if (dbg)
            std::fprintf(stderr, "  solved directly: %s, %.2fs (%zu unknowns, %zu kept out, factor %zu entries, %zu MB)\n",
                         useDirect ? "yes" : made == SparseSchurSolver::Result::TooLarge ? "no, the factor too large" : "no, not positive definite",
                         std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), nr, direct.lateCount(), direct.factorEntries(),
                         direct.factorBytes() >> 20);
        if (!useDirect) direct = SparseSchurSolver();
    }
    // Most of the pass's memory is taken now (the factor too).
    if (systemHook()) systemHook()();
    if (!go()) return out;
    int its = useDirect ? 0 : solveNow(3000, 1e-7), rounds = 0;
    if (dbg) std::fprintf(stderr, "  first solve %d its %.2fs (%zu unknowns, %zu free, %d lines held exactly, %zu weighted rows)\n", its,
                          std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), ndof, nr, heldExactly, rows.size());
    out.integers = int(pending.size());
    // The whole number an unknown goes to: the nearest; but a run without a quarter turn (round a handle: a torus's
    // ring, a tube) steps across by less than one grid step towards 0, so its rings close on themselves instead of
    // winding on as a spiral.
    auto whole = [&](int j) {
        const double v = y[size_t(j)];
        const size_t node = size_t(orig[size_t(j)]) / 2;
        if (node >= nv && chainRot[node - nv] == 0 && std::abs(v) < 1) return 0.0;
        return std::round(v);
    };
    // Which to decide first: a handle's twist (taken to 0) before everything else, so the rest follows it; then the
    // nearest to whole.
    auto gap = [&](int j) {
        const double v = y[size_t(j)];
        const size_t node = size_t(orig[size_t(j)]) / 2;
        if (node >= nv && chainRot[node - nv] == 0 && std::abs(v) < 1) return -1.0;
        return std::abs(v - std::round(v));
    };
    while (!pending.empty()) {
        if (!go()) return out;
        std::sort(pending.begin(), pending.end(), [&](int a, int b) {
            return gap(a) < gap(b);
        });
        size_t take = std::max<size_t>(1, (pending.size() + 2) / 3);
        while (take < pending.size() && gap(pending[take]) < 0.05) ++take;
        for (size_t k = 0; k < take; ++k) {
            y[size_t(pending[k])] = whole(pending[k]);
            fixed[size_t(pending[k])] = 1;
            if (useDirect) {
                lateHeld[size_t(lateAt[size_t(pending[k])])] = 1;
                lateValue[size_t(lateAt[size_t(pending[k])])] = y[size_t(pending[k])];
            }
        }
        pending.erase(pending.begin(), pending.begin() + std::ptrdiff_t(take));
        int roundIts = 0;
        if (useDirect) {
            if (direct.solveLate(lateHeld, lateValue)) {
                for (int j : pending) y[size_t(j)] = lateValue[size_t(lateAt[size_t(j)])];
            } else {
                // The rest by iteration, from every unknown as the last direct solve left it.
                direct.expand(lateValue, y);
                useDirect = false;
                direct = SparseSchurSolver();
                if (dbg) std::fprintf(stderr, "    a round's direct solve failed: the rest by iteration\n");
            }
        }
        if (!useDirect) roundIts = solveNow(1000, pending.empty() ? 1e-7 : 1e-4);
        its += roundIts;
        if (!go()) return out;
        ++rounds;
        if (dbg)
            std::fprintf(stderr, "    round %d: %zu fixed, %zu left, %d its, %.2fs\n", rounds, take, pending.size(), roundIts,
                         std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    if (useDirect) direct.expand(lateValue, y);
    direct = SparseSchurSolver();
    if (dbg) std::fprintf(stderr, "  all solves %d its, %d rounds, %.2fs\n", its, rounds, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    if (dbg)
        for (int c = 0; c < chains; ++c) {
            double st[2] = {0, 0};
            for (int k = 0; k < 2; ++k) {
                Lin l;
                dofLin(2 * (nv + size_t(c)) + size_t(k), 1, l);
                for (const auto& [j, d] : l) st[k] += d * y[size_t(j)];
            }
            std::fprintf(stderr, "  run %d: step %.3f, %.3f\n", c, st[0], st[1]);
        }

    // ---- (u, v) at every corner
    out.uv.resize(3 * nf);
    for (size_t c = 0; c < 3 * nf && legacy; ++c) {
        double u = 0, v = 0;
        for (const auto& [m, M] : blocksOf(copyOf[c])) {
            u += M.a * y[2 * size_t(m)] + M.b * y[2 * size_t(m) + 1];
            v += M.c * y[2 * size_t(m)] + M.d * y[2 * size_t(m) + 1];
        }
        out.uv[c] = {u, v};
    }
    for (size_t c = 0; c < 3 * nf && !legacy; ++c) {
        const size_t cp = size_t(copyOf[c]);
        double u = 0, v = 0;
        for (size_t t = copyStart[cp]; t < copyStart[cp + 1]; ++t) {
            u += copyTerms[t].cu * y[size_t(copyTerms[t].j)];
            v += copyTerms[t].cv * y[size_t(copyTerms[t].j)];
        }
        out.uv[c] = {u, v};
    }
    for (size_t f = 0; f < nf; ++f) {
        const auto &a = out.uv[3 * f], &b = out.uv[3 * f + 1], &c = out.uv[3 * f + 2];
        if ((b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]) <= 0) ++out.flipped;
    }
    {
        double st = 0, at = 0;
        int badStretch = 0;
        for (size_t f = 0; f < nf; ++f) {
            if (area[f] <= 1e-300) continue;
            const auto& F = in.F[f];
            V3 gu(0, 0, 0), gv(0, 0, 0);
            for (int k = 0; k < 3; ++k) {
                const V3 g = cross(fn[f], in.V[size_t(F[size_t((k + 2) % 3)])] - in.V[size_t(F[size_t((k + 1) % 3)])]) / (2 * area[f]);
                gu += g * out.uv[3 * f + size_t(k)][0];
                gv += g * out.uv[3 * f + size_t(k)][1];
            }
            // Singular values of the 2 x 2 slope (in the triangle's plane), times the step.
            const double a = dot(gu, gu), b = dot(gu, gv), d = dot(gv, gv);
            const double tr = 0.5 * (a + d), disc = std::sqrt(std::max(0.0, 0.25 * (a - d) * (a - d) + b * b));
            const double s1 = std::sqrt(std::max(0.0, tr + disc)) * in.step[f], s2 = std::sqrt(std::max(0.0, tr - disc)) * in.step[f];
            st += area[f] * 0.5 * (std::abs(s1 - 1) + std::abs(s2 - 1));
            if (s2 < 0.5 || s1 > 2) ++badStretch;
            at += area[f];
        }
        out.stretch = at > 0 ? st / at : 0;
        if (std::getenv("DNURBS_QUADREMESH_DEBUG")) std::fprintf(stderr, "  %d triangles stretched past 2:1\n", badStretch);
        double off = 0;
        int no = 0;
        for (size_t k = 0; k < edges.size(); ++k) {
            if (isoCoord[k] < 0) continue;
            const int f = edges[k].f[0];
            for (int p : {edges[k].a, edges[k].b}) {
                const double c = out.uv[size_t(cornerOf(f, p))][size_t(isoCoord[k])];
                off += std::abs(c - std::round(c));
                ++no;
            }
        }
        out.isoOff = no ? off / no : 0;
    }
    out.ok = true;
    return out;
}

}  // namespace

void setSeamlessSystemHook(std::function<void()> hook)
{
    systemHook() = std::move(hook);
}

SeamlessParam seamlessParam(const SeamlessParamInput& in)
{
    // Card 39W1: the lines along hard edges held exactly (eliminated) only with DNURBS_QUADREMESH_EXACTLINES. On the
    // 39T benchmark it made nothing faster once the rounds solve as before, and it changed the box with a hole and
    // fillets (2000 quads; better on five measures, three points fewer sharp edges kept): the solve there does not
    // converge and any change in the sums changes its rounding. Without it the system is the one from before 39W1,
    // summed in the same order, so every result is the same as before.
    int held = 0;
    return layOut(in, std::getenv("DNURBS_QUADREMESH_EXACTLINES") != nullptr, held);
}

}  // namespace dn
