// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/MeshBoolean.h"

#include <algorithm>
#include <cstdlib>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "core/MeshEvenFlat.h"
#include "core/MeshHoles.h"
#include "core/Meshing.h"

namespace dn {

namespace {

// ---------------------------------------------------------------- exact signs
//
// Sums and products of doubles kept as lists of non-overlapping doubles (smallest first), so nothing is rounded away;
// the sign of such a sum is the sign of its largest part. Used only when the plain floating-point determinant is too
// close to zero to trust (the error bound is the usual one for this way of writing the determinant).

using Exp = std::vector<double>;

inline void twoSum(double a, double b, double& x, double& y)
{
    x = a + b;
    const double bv = x - a;
    const double av = x - bv;
    y = (a - av) + (b - bv);
}

inline void twoProd(double a, double b, double& x, double& y)
{
    x = a * b;
    y = std::fma(a, b, -x);
}

Exp grow(const Exp& e, double b)
{
    Exp h;
    h.reserve(e.size() + 1);
    double q = b;
    for (double ei : e) {
        double x, y;
        twoSum(q, ei, x, y);
        if (y != 0) h.push_back(y);
        q = x;
    }
    if (q != 0 || h.empty()) h.push_back(q);
    return h;
}

Exp add(const Exp& e, const Exp& f)
{
    Exp r = e;
    for (double x : f) r = grow(r, x);
    return r;
}

Exp neg(Exp e)
{
    for (double& x : e) x = -x;
    return e;
}

Exp scale(const Exp& e, double b)
{
    Exp r;
    for (double x : e) {
        double hi, lo;
        twoProd(x, b, hi, lo);
        r = grow(r, lo);
        r = grow(r, hi);
    }
    return r;
}

Exp mul(const Exp& e, const Exp& f)
{
    Exp r;
    for (double x : f) r = add(r, scale(e, x));
    return r;
}

Exp dif(double a, double b)
{
    double x, y;
    twoSum(a, -b, x, y);
    return y != 0 ? Exp{y, x} : Exp{x};
}

int sgn(const Exp& e)
{
    for (auto it = e.rbegin(); it != e.rend(); ++it)
        if (*it != 0) return *it > 0 ? 1 : -1;
    return 0;
}

constexpr double kEps = 1.1102230246251565e-16;  // 2^-53

// Sign of ((b − a) × (c − a)) · (d − a): d above (+) or below (−) the plane of a, b, c turning counterclockwise.
int orient3d(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, const ON_3dPoint& d)
{
    const double bx = b.x - a.x, by = b.y - a.y, bz = b.z - a.z;
    const double cx = c.x - a.x, cy = c.y - a.y, cz = c.z - a.z;
    const double dx = d.x - a.x, dy = d.y - a.y, dz = d.z - a.z;
    const double m1 = cy * dz - cz * dy, m2 = cz * dx - cx * dz, m3 = cx * dy - cy * dx;
    const double det = bx * m1 + by * m2 + bz * m3;
    const double perm = std::fabs(bx) * (std::fabs(cy * dz) + std::fabs(cz * dy)) +
                        std::fabs(by) * (std::fabs(cz * dx) + std::fabs(cx * dz)) +
                        std::fabs(bz) * (std::fabs(cx * dy) + std::fabs(cy * dx));
    const double bound = (7.0 + 56.0 * kEps) * kEps * perm;
    if (det > bound) return 1;
    if (-det > bound) return -1;
    const Exp BX = dif(b.x, a.x), BY = dif(b.y, a.y), BZ = dif(b.z, a.z);
    const Exp CX = dif(c.x, a.x), CY = dif(c.y, a.y), CZ = dif(c.z, a.z);
    const Exp DX = dif(d.x, a.x), DY = dif(d.y, a.y), DZ = dif(d.z, a.z);
    const Exp M1 = add(mul(CY, DZ), neg(mul(CZ, DY)));
    const Exp M2 = add(mul(CZ, DX), neg(mul(CX, DZ)));
    const Exp M3 = add(mul(CX, DY), neg(mul(CY, DX)));
    return sgn(add(add(mul(BX, M1), mul(BY, M2)), mul(BZ, M3)));
}

// Sign of (q − p) × (r − p) in a plane.
int orient2d(double px, double py, double qx, double qy, double rx, double ry)
{
    const double l = (qx - px) * (ry - py), r = (qy - py) * (rx - px);
    const double det = l - r;
    const double bound = (3.0 + 16.0 * kEps) * kEps * (std::fabs(l) + std::fabs(r));
    if (det > bound) return 1;
    if (-det > bound) return -1;
    // The four differences exact (points on a grid, one coordinate the same: most of a box's): each product is two
    // doubles, and the sign of their sum is found in a few numbers on the stack, with no list made.
    double ax, ae, bx, be, cx, ce, dx, de;
    twoSum(qx, -px, ax, ae), twoSum(ry, -py, bx, be), twoSum(qy, -py, cx, ce), twoSum(rx, -px, dx, de);
    if (ae == 0 && be == 0 && ce == 0 && de == 0) {
        double v[4];
        twoProd(ax, bx, v[1], v[0]);
        twoProd(cx, dx, v[3], v[2]);
        v[2] = -v[2], v[3] = -v[3];
        double e[4];
        int n = 0;
        for (double q : v) {  // grown one number at a time, as grow() does
            int k = 0;
            for (int j = 0; j < n; ++j) {
                double x, y;
                twoSum(q, e[j], x, y);
                if (y != 0) e[k++] = y;
                q = x;
            }
            e[k++] = q;
            n = k;
        }
        for (int j = n - 1; j >= 0; --j)
            if (e[j] != 0) return e[j] > 0 ? 1 : -1;
        return 0;
    }
    return sgn(add(mul(dif(qx, px), dif(ry, py)), neg(mul(dif(qy, py), dif(rx, px)))));
}

// ---------------------------------------------------------------- the meshes as triangles

ON_3dPoint vertexOf(const ON_Mesh& m, int i)
{
    return m.HasDoublePrecisionVertices() ? m.m_dV[i] : ON_3dPoint(m.m_V[i]);
}

struct PointHash {
    size_t operator()(const std::array<std::uint64_t, 3>& k) const
    {
        std::uint64_t h = 1469598103934665603ull;
        for (std::uint64_t x : k) h = (h ^ x) * 1099511628211ull ^ (x >> 29);
        return size_t(h);
    }
};

std::uint64_t bitsOf(double d)
{
    if (d == 0) d = 0;  // −0 is 0
    std::uint64_t u;
    std::memcpy(&u, &d, sizeof u);
    return u;
}

std::uint64_t pairKey(int a, int b)
{
    if (a > b) std::swap(a, b);
    return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b);
}

struct Tri {
    std::array<int, 3> v;  // corners: global point numbers
    std::array<int, 3> e;  // edges: e[k] runs from v[k] to v[k + 1]
};

struct MeshIn {
    std::vector<Tri> tris;
    std::vector<std::pair<int, int>> edges;  // global numbers, smaller first
    std::vector<char> sharp;                 // the input had different vertices on its two sides
    std::unordered_map<std::uint64_t, int> edgeOf;
};

// Every corner of both meshes, one number per place.
struct Places {
    std::vector<ON_3dPoint> at;
    std::unordered_map<std::array<std::uint64_t, 3>, int, PointHash> index;
    int of(const ON_3dPoint& p)
    {
        const std::array<std::uint64_t, 3> k{bitsOf(p.x), bitsOf(p.y), bitsOf(p.z)};
        auto it = index.find(k);
        if (it != index.end()) return it->second;
        const int n = int(at.size());
        at.push_back(p);
        index.emplace(k, n);
        return n;
    }
};

bool collinear(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    return orient2d(a.x, a.y, b.x, b.y, c.x, c.y) == 0 && orient2d(a.y, a.z, b.y, b.z, c.y, c.z) == 0 &&
           orient2d(a.z, a.x, b.z, b.x, c.z, c.x) == 0;
}

MeshIn trianglesOf(const ON_Mesh& m, Places& places)
{
    MeshIn in;
    std::vector<int> g(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) g[size_t(i)] = places.of(vertexOf(m, i));
    std::unordered_map<std::uint64_t, std::uint64_t> firstPair;  // edge → the input vertex pair first seen on it
    auto addTri = [&](int o0, int o1, int o2) {
        const int o[3] = {o0, o1, o2};
        Tri t;
        for (int k = 0; k < 3; ++k) t.v[size_t(k)] = g[size_t(o[k])];
        if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) return;
        if (collinear(places.at[size_t(t.v[0])], places.at[size_t(t.v[1])], places.at[size_t(t.v[2])])) return;
        for (int k = 0; k < 3; ++k) {
            const int a = t.v[size_t(k)], b = t.v[size_t((k + 1) % 3)];
            const std::uint64_t key = pairKey(a, b);
            const std::uint64_t orig = pairKey(o[k], o[(k + 1) % 3]);
            auto it = in.edgeOf.find(key);
            int e;
            if (it == in.edgeOf.end()) {
                e = int(in.edges.size());
                in.edges.emplace_back(std::min(a, b), std::max(a, b));
                in.sharp.push_back(0);
                in.edgeOf.emplace(key, e);
                firstPair.emplace(key, orig);
            } else {
                e = it->second;
                if (firstPair[key] != orig) in.sharp[size_t(e)] = 1;
            }
            t.e[size_t(k)] = e;
        }
        in.tris.push_back(t);
    };
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        addTri(F.vi[0], F.vi[1], F.vi[2]);
        if (F.IsQuad()) addTri(F.vi[0], F.vi[2], F.vi[3]);
    }
    return in;
}

double signedVolume(const MeshIn& in, const std::vector<ON_3dPoint>& at)
{
    ON_BoundingBox box;
    for (const Tri& t : in.tris)
        for (int v : t.v) box.Set(at[size_t(v)], true);
    const ON_3dPoint o = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
    double v = 0;
    for (const Tri& t : in.tris)
        v += ON_CrossProduct(at[size_t(t.v[0])] - o, at[size_t(t.v[1])] - o) * (at[size_t(t.v[2])] - o) / 6;
    return v;
}

void flip(MeshIn& in)
{
    for (Tri& t : in.tris) {
        std::swap(t.v[1], t.v[2]);
        // edges: (v0,v2), (v2,v1), (v1,v0) after the swap
        const std::array<int, 3> e = t.e;
        t.e = {e[2], e[1], e[0]};
    }
}

// ---------------------------------------------------------------- boxes of triangles

struct Bvh {
    struct Node {
        double lo[3], hi[3];
        int left = -1, right = -1, start = 0, count = 0;
    };
    std::vector<Node> nodes;
    std::vector<int> items;
    std::vector<std::array<double, 6>> boxes;

    int build(int start, int count)
    {
        Node n;
        for (int k = 0; k < 3; ++k) n.lo[k] = 1e300, n.hi[k] = -1e300;
        for (int i = start; i < start + count; ++i) {
            const auto& b = boxes[size_t(items[size_t(i)])];
            for (int k = 0; k < 3; ++k) n.lo[k] = std::min(n.lo[k], b[size_t(k)]), n.hi[k] = std::max(n.hi[k], b[size_t(k + 3)]);
        }
        const int id = int(nodes.size());
        nodes.push_back(n);
        if (count <= 8) {
            nodes[size_t(id)].start = start;
            nodes[size_t(id)].count = count;
            return id;
        }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (n.hi[k] - n.lo[k] > n.hi[axis] - n.lo[axis]) axis = k;
        const int mid = start + count / 2;
        std::nth_element(items.begin() + start, items.begin() + mid, items.begin() + start + count, [&](int a, int b) {
            return boxes[size_t(a)][size_t(axis)] + boxes[size_t(a)][size_t(axis + 3)] <
                   boxes[size_t(b)][size_t(axis)] + boxes[size_t(b)][size_t(axis + 3)];
        });
        const int l = build(start, mid - start);
        const int r = build(mid, start + count - mid);
        nodes[size_t(id)].left = l;
        nodes[size_t(id)].right = r;
        return id;
    }

    template <class F>
    void query(const std::array<double, 6>& b, F&& f) const
    {
        if (nodes.empty()) return;
        std::vector<int> stack{0};
        while (!stack.empty()) {
            const Node& n = nodes[size_t(stack.back())];
            stack.pop_back();
            bool hit = true;
            for (int k = 0; k < 3 && hit; ++k) hit = n.lo[k] <= b[size_t(k + 3)] && b[size_t(k)] <= n.hi[k];
            if (!hit) continue;
            if (n.left < 0) {
                for (int i = n.start; i < n.start + n.count; ++i) {
                    const auto& c = boxes[size_t(items[size_t(i)])];
                    bool h = true;
                    for (int k = 0; k < 3 && h; ++k) h = c[size_t(k)] <= b[size_t(k + 3)] && b[size_t(k)] <= c[size_t(k + 3)];
                    if (h) f(items[size_t(i)]);
                }
            } else {
                stack.push_back(n.left);
                stack.push_back(n.right);
            }
        }
    }
};

std::array<double, 6> boxOf(const Tri& t, const std::vector<ON_3dPoint>& at)
{
    std::array<double, 6> b{1e300, 1e300, 1e300, -1e300, -1e300, -1e300};
    for (int v : t.v) {
        const ON_3dPoint& p = at[size_t(v)];
        for (int k = 0; k < 3; ++k) b[size_t(k)] = std::min(b[size_t(k)], p[k]), b[size_t(k + 3)] = std::max(b[size_t(k + 3)], p[k]);
    }
    return b;
}

// ---------------------------------------------------------------- winding number

// How many times the closed triangles wind round p (1 inside, 0 outside), from the solid angles they cover.
double windingNumber(const MeshIn& in, const std::vector<ON_3dPoint>& at, const ON_3dPoint& p)
{
    double sum = 0;
    for (const Tri& t : in.tris) {
        const ON_3dVector a = at[size_t(t.v[0])] - p, b = at[size_t(t.v[1])] - p, c = at[size_t(t.v[2])] - p;
        const double la = a.Length(), lb = b.Length(), lc = c.Length();
        const double num = a * ON_CrossProduct(b, c);
        const double den = la * lb * lc + (a * b) * lc + (a * c) * lb + (b * c) * la;
        sum += 2 * std::atan2(num, den);
    }
    return sum / (4 * ON_PI);
}

// ---------------------------------------------------------------- the engine

struct Simplex {
    int dim = -1;  // 0 a corner (global number), 1 an edge, 2 a triangle (of that mesh)
    int id = -1;
};

struct Pt {
    ON_3dPoint p;
    Simplex s[2];
};

struct SubTri {
    std::array<int, 3> p;  // point numbers, counterclockwise seen from the triangle's front
    int m = 0, t = 0;
    int on = 0;  // 0: not lying on the other mesh; 1: on it facing the same way; 2: facing the other way
    int region = -1;
};

enum Class { Out = 0, In = 1, OnSame = 2, OnOpposite = 3 };

class Engine {
public:
    Places places;
    MeshIn M[2];
    std::vector<Pt> pts;
    std::unordered_map<std::uint64_t, int> keyToPt;
    std::vector<int> vertexPt;
    std::vector<std::vector<int>> onEdge[2];                    // per edge: points inside it
    std::vector<std::vector<int>> chains[2];                    // per edge: its points in order, first to second end
    std::vector<std::vector<std::pair<int, int>>> segs[2];      // per triangle: cuts through it
    std::vector<std::vector<int>> cop[2];                       // per triangle: triangles of the other mesh it overlaps in its plane
    std::unordered_set<std::uint64_t> cuts;                     // point pairs along which the meshes cross
    std::vector<std::vector<char>> hasVertex;                   // [mesh][global]
    std::vector<SubTri> subs;
    std::vector<int> regionClass;
    bool met = false;
    int lostFaces = 0;
    bool closed[2] = {true, true};

    void load(const ON_Mesh& a, const ON_Mesh& b, bool aMayBeOpen)
    {
        M[0] = trianglesOf(a, places);
        M[1] = trianglesOf(b, places);
        hasVertex.assign(2, std::vector<char>(places.at.size(), 0));
        for (int m = 0; m < 2; ++m)
            for (const Tri& t : M[m].tris)
                for (int v : t.v) hasVertex[size_t(m)][size_t(v)] = 1;
        // Closed meshes are turned outward; an open one (Split's) stays as it is.
        for (int m = 0; m < 2; ++m)
            if (closed[m] && !(m == 0 && aMayBeOpen && !closed[0]) && signedVolume(M[m], places.at) < 0) flip(M[m]);
        vertexPt.assign(places.at.size(), -1);
        for (int m = 0; m < 2; ++m) {
            onEdge[m].assign(M[m].edges.size(), {});
            segs[m].assign(M[m].tris.size(), {});
            cop[m].assign(M[m].tris.size(), {});
        }
    }

    // ---- points

    int pointOfVertex(int g)
    {
        if (vertexPt[size_t(g)] >= 0) return vertexPt[size_t(g)];
        Pt p;
        p.p = places.at[size_t(g)];
        for (int m = 0; m < 2; ++m)
            if (hasVertex[size_t(m)][size_t(g)]) p.s[m] = {0, g};
        pts.push_back(p);
        const int id = int(pts.size()) - 1;
        vertexPt[size_t(g)] = id;
        keyToPt.emplace(std::uint64_t(g), id);
        return id;
    }

    ON_3dPoint position(const Simplex& sa, const Simplex& sb) const
    {
        auto edgeEnds = [&](int m, int e, ON_3dPoint& p0, ON_3dPoint& p1) {
            p0 = places.at[size_t(M[m].edges[size_t(e)].first)];
            p1 = places.at[size_t(M[m].edges[size_t(e)].second)];
        };
        if (sa.dim == 1 && sb.dim == 1) {
            ON_3dPoint p0, p1, q0, q1;
            edgeEnds(0, sa.id, p0, p1);
            edgeEnds(1, sb.id, q0, q1);
            const ON_3dVector d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
            const double a = d1 * d1, e = d2 * d2, b = d1 * d2, c = d1 * r, f = d2 * r;
            const double den = a * e - b * b;
            double s = 0.5, t = 0.5;
            if (den > 0) {
                s = std::clamp((b * f - c * e) / den, 0.0, 1.0);
                t = std::clamp((a * f - b * c) / den, 0.0, 1.0);
            }
            return 0.5 * ((p0 + s * d1) + (q0 + t * d2));
        }
        // an edge of one mesh through a triangle of the other
        const int em = sa.dim == 1 ? 0 : 1;
        const Simplex& se = em == 0 ? sa : sb;
        const Simplex& st = em == 0 ? sb : sa;
        ON_3dPoint p0, p1;
        edgeEnds(em, se.id, p0, p1);
        const Tri& T = M[1 - em].tris[size_t(st.id)];
        const ON_3dPoint t0 = places.at[size_t(T.v[0])], t1 = places.at[size_t(T.v[1])], t2 = places.at[size_t(T.v[2])];
        const ON_3dVector n = ON_CrossProduct(t1 - t0, t2 - t0);
        const double d0 = n * (p0 - t0), d1 = n * (p1 - t0);
        const double s = d0 == d1 ? 0.5 : std::clamp(d0 / (d0 - d1), 0.0, 1.0);
        return p0 + s * (p1 - p0);
    }

    // The point lying on simplex sa of the first mesh and sb of the second.
    int pointFor(const Simplex& sa, const Simplex& sb)
    {
        int id;
        if (sa.dim == 0 || sb.dim == 0) {
            id = pointOfVertex(sa.dim == 0 ? sa.id : sb.id);
        } else {
            std::uint64_t key;
            if (sa.dim == 1 && sb.dim == 1) key = (1ull << 62) | (std::uint64_t(sa.id) << 31) | std::uint64_t(sb.id);
            else if (sa.dim == 1) key = (2ull << 62) | (std::uint64_t(sa.id) << 31) | std::uint64_t(sb.id);
            else key = (3ull << 62) | (std::uint64_t(sb.id) << 31) | std::uint64_t(sa.id);
            auto it = keyToPt.find(key);
            if (it != keyToPt.end()) {
                id = it->second;
            } else {
                Pt p;
                p.p = position(sa, sb);
                pts.push_back(p);
                id = int(pts.size()) - 1;
                keyToPt.emplace(key, id);
            }
        }
        Pt& p = pts[size_t(id)];
        const Simplex s2[2] = {sa, sb};
        for (int m = 0; m < 2; ++m) {
            if (p.s[m].dim >= 0) continue;
            p.s[m] = s2[m];
            if (s2[m].dim == 1) onEdge[m][size_t(s2[m].id)].push_back(id);
        }
        return id;
    }

    // ---- crossing triangles

    static Simplex fromZeros(const Tri& T, int tri, const int s[3])
    {
        int zeros = 0, nonzero = -1, zero = -1;
        for (int k = 0; k < 3; ++k) {
            if (s[k] == 0) ++zeros, zero = k;
            else nonzero = k;
        }
        if (zeros == 0) return {2, tri};
        if (zeros == 1) return {1, T.e[size_t(zero)]};
        if (zeros == 2) return {0, T.v[size_t((nonzero + 2) % 3)]};
        return {2, tri};
    }

    void addCut(int ta, int tb, int p, int q)
    {
        if (p == q) return;
        segs[0][size_t(ta)].emplace_back(p, q);
        segs[1][size_t(tb)].emplace_back(p, q);
        cuts.insert(pairKey(p, q));
        met = true;
    }

    void crossPair(int ta, int tb)
    {
        const Tri& A = M[0].tris[size_t(ta)];
        const Tri& B = M[1].tris[size_t(tb)];
        ON_3dPoint pa[3], pb[3];
        for (int k = 0; k < 3; ++k) pa[k] = places.at[size_t(A.v[size_t(k)])], pb[k] = places.at[size_t(B.v[size_t(k)])];
        int sA[3], sB[3];
        for (int i = 0; i < 3; ++i) sA[i] = orient3d(pb[0], pb[1], pb[2], pa[i]);
        if ((sA[0] > 0 && sA[1] > 0 && sA[2] > 0) || (sA[0] < 0 && sA[1] < 0 && sA[2] < 0)) return;
        if (sA[0] == 0 && sA[1] == 0 && sA[2] == 0) return coplanarPair(ta, tb, pa, pb);
        for (int k = 0; k < 3; ++k) sB[k] = orient3d(pa[0], pa[1], pa[2], pb[k]);
        if ((sB[0] > 0 && sB[1] > 0 && sB[2] > 0) || (sB[0] < 0 && sB[1] < 0 && sB[2] < 0)) return;
        if (sB[0] == 0 && sB[1] == 0 && sB[2] == 0) return coplanarPair(ta, tb, pa, pb);

        struct End {
            int i, j;  // a corner (j: a corner off the other plane) or an edge from i to j
            bool corner;
        };
        auto ends = [](const int s[3], std::vector<End>& out) {
            int off = -1;
            for (int i = 0; i < 3; ++i)
                if (s[i] != 0) off = i;
            for (int i = 0; i < 3; ++i)
                if (s[i] == 0) out.push_back({i, off, true});
            for (int i = 0; i < 3; ++i) {
                const int j = (i + 1) % 3;
                if (s[i] * s[j] < 0) out.push_back({i, j, false});
            }
        };
        std::vector<End> ea, eb;
        ends(sA, ea);
        ends(sB, eb);
        int found[8];
        int nFound = 0;
        auto take = [&](int id) {
            for (int k = 0; k < nFound; ++k)
                if (found[k] == id) return;
            if (nFound < 8) found[nFound++] = id;
        };
        // A's ends on B's plane, kept where they lie in B's triangle. For a point X of B's plane, the side of B's edge
        // (k, l) it lies on is sign(orient3d(b_k, b_l, X, Y)) times the side of B's plane that Y lies on; with X on A's
        // edge from a_i to a_j and Y = a_j, the first sign is that of orient3d(b_k, b_l, a_i, a_j).
        for (const End& x : ea) {
            int s[3];
            bool in = true;
            for (int k = 0; k < 3 && in; ++k) {
                s[k] = orient3d(pb[k], pb[(k + 1) % 3], pa[x.i], pa[x.j]) * sA[x.j];
                in = s[k] >= 0;
            }
            if (!in) continue;
            const Simplex sa = x.corner ? Simplex{0, A.v[size_t(x.i)]} : Simplex{1, A.e[size_t(x.i)]};
            take(pointFor(sa, fromZeros(B, tb, s)));
        }
        for (const End& x : eb) {
            int s[3];
            bool in = true;
            for (int i = 0; i < 3 && in; ++i) {
                s[i] = orient3d(pa[i], pa[(i + 1) % 3], pb[x.i], pb[x.j]) * sB[x.j];
                in = s[i] >= 0;
            }
            if (!in) continue;
            const Simplex sb = x.corner ? Simplex{0, B.v[size_t(x.i)]} : Simplex{1, B.e[size_t(x.i)]};
            take(pointFor(fromZeros(A, ta, s), sb));
        }
        if (nFound == 2) addCut(ta, tb, found[0], found[1]);
        else if (nFound > 2) {
            // Cannot happen with exact signs; keep the two farthest apart.
            int bi = 0, bj = 1;
            double best = -1;
            for (int i = 0; i < nFound; ++i)
                for (int j = i + 1; j < nFound; ++j) {
                    const double d = pts[size_t(found[i])].p.DistanceTo(pts[size_t(found[j])].p);
                    if (d > best) best = d, bi = i, bj = j;
                }
            addCut(ta, tb, found[bi], found[bj]);
        }
    }

    // Two triangles in one plane: the overlap's corners, and the parts of each one's edges inside the other as cuts.
    void coplanarPair(int ta, int tb, const ON_3dPoint* pa, const ON_3dPoint* pb)
    {
        const Tri& A = M[0].tris[size_t(ta)];
        const Tri& B = M[1].tris[size_t(tb)];
        const ON_3dVector n = ON_CrossProduct(pa[1] - pa[0], pa[2] - pa[0]);
        int ax = 0;
        for (int k = 1; k < 3; ++k)
            if (std::fabs(n[k]) > std::fabs(n[ax])) ax = k;
        const int u = (ax + 1) % 3, v = (ax + 2) % 3;
        auto o2 = [&](const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& r) {
            return orient2d(p[u], p[v], q[u], q[v], r[u], r[v]);
        };
        const int fa = o2(pa[0], pa[1], pa[2]), fb = o2(pb[0], pb[1], pb[2]);
        if (fa == 0 || fb == 0) return;
        struct CP {
            Simplex sa, sb;
        };
        std::vector<CP> cps;
        for (int i = 0; i < 3; ++i) {
            int s[3];
            bool in = true;
            for (int k = 0; k < 3 && in; ++k) s[k] = o2(pb[k], pb[(k + 1) % 3], pa[i]) * fb, in = s[k] >= 0;
            if (in) cps.push_back({{0, A.v[size_t(i)]}, fromZeros(B, tb, s)});
        }
        for (int k = 0; k < 3; ++k) {
            int s[3];
            bool in = true;
            for (int i = 0; i < 3 && in; ++i) s[i] = o2(pa[i], pa[(i + 1) % 3], pb[k]) * fa, in = s[i] >= 0;
            if (in) cps.push_back({fromZeros(A, ta, s), {0, B.v[size_t(k)]}});
        }
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k) {
                const ON_3dPoint &a0 = pa[i], &a1 = pa[(i + 1) % 3], &b0 = pb[k], &b1 = pb[(k + 1) % 3];
                if (o2(a0, a1, b0) * o2(a0, a1, b1) < 0 && o2(b0, b1, a0) * o2(b0, b1, a1) < 0)
                    cps.push_back({{1, A.e[size_t(i)]}, {1, B.e[size_t(k)]}});
            }
        std::vector<std::pair<int, CP>> ids;
        for (const CP& c : cps) {
            const int id = pointFor(c.sa, c.sb);
            bool dup = false;
            for (auto& d : ids) dup = dup || d.first == id;
            if (!dup) ids.emplace_back(id, c);
        }
        if (ids.size() < 3) return;  // touching along a line or at a point: no overlap
        met = true;
        cop[0][size_t(ta)].push_back(tb);
        cop[1][size_t(tb)].push_back(ta);
        // Each edge of either triangle, as far as it runs inside the other.
        auto along = [&](int m, const Tri& T, int k) {
            const int e = T.e[size_t(k)];
            const int v0 = T.v[size_t(k)], v1 = T.v[size_t((k + 1) % 3)];
            std::vector<int> on;
            for (auto& [id, c] : ids) {
                const Simplex& s = m == 0 ? c.sa : c.sb;
                if ((s.dim == 1 && s.id == e) || (s.dim == 0 && (s.id == v0 || s.id == v1))) on.push_back(id);
            }
            if (on.size() < 2) return;
            const ON_3dPoint p0 = places.at[size_t(v0)];
            const ON_3dVector d = places.at[size_t(v1)] - p0;
            std::sort(on.begin(), on.end(), [&](int x, int y) { return (pts[size_t(x)].p - p0) * d < (pts[size_t(y)].p - p0) * d; });
            for (size_t i = 0; i + 1 < on.size(); ++i) addCut(ta, tb, on[i], on[i + 1]);
        };
        for (int k = 0; k < 3; ++k) along(0, A, k), along(1, B, k);
    }

    void intersect()
    {
        Bvh bvh;
        bvh.boxes.reserve(M[1].tris.size());
        for (const Tri& t : M[1].tris) bvh.boxes.push_back(boxOf(t, places.at));
        bvh.items.resize(M[1].tris.size());
        std::iota(bvh.items.begin(), bvh.items.end(), 0);
        if (!bvh.items.empty()) bvh.build(0, int(bvh.items.size()));
        for (size_t ta = 0; ta < M[0].tris.size(); ++ta)
            bvh.query(boxOf(M[0].tris[ta], places.at), [&](int tb) { crossPair(int(ta), tb); });
    }

    // ---- crossings at one place

    // Whether the lower of two simplices of mesh m lies on the other (or one of them is none).
    bool fits(int m, const Simplex& a, const Simplex& b) const
    {
        if (a.dim < 0 || b.dim < 0) return true;
        const Simplex &lo = a.dim <= b.dim ? a : b, &hi = a.dim <= b.dim ? b : a;
        if (lo.dim == hi.dim) return lo.id == hi.id;
        if (hi.dim == 1) {
            const auto& e = M[m].edges[size_t(hi.id)];
            return lo.id == e.first || lo.id == e.second;
        }
        const Tri& T = M[m].tris[size_t(hi.id)];
        const auto& on = lo.dim == 0 ? T.v : T.e;
        return lo.id == on[0] || lo.id == on[1] || lo.id == on[2];
    }

    // The signs are exact, but a crossing's place is worked out in doubles: an edge passing a last digit beside an edge
    // (or a corner) of the other mesh gave two crossings at one place, which the cut then ran between or not, as the
    // rounding fell: about every second ball cut by a plane whose diagonal passes its points stayed in one piece. Two
    // crossings as good as at one place, where the one's edge or corner bounds the other's triangle or edge, are one.
    void mergeClose()
    {
        ON_BoundingBox box;
        for (const Tri& t : M[0].tris)
            for (int v : t.v) box.Set(places.at[size_t(v)], true);
        if (pts.empty() || !box.IsValid()) return;
        for (int m = 0; m < 2; ++m)  // the corners a crossing may lie on
            for (size_t e = 0; e < M[m].edges.size(); ++e)
                if (!onEdge[m][e].empty()) pointOfVertex(M[m].edges[e].first), pointOfVertex(M[m].edges[e].second);
        const double tol = 1e-12 * (box.Diagonal().Length() + box.m_min.MaximumCoordinate() + box.m_max.MaximumCoordinate());
        const int n = int(pts.size());
        std::vector<int> order(static_cast<size_t>(n)), to(static_cast<size_t>(n));
        std::iota(order.begin(), order.end(), 0);
        std::iota(to.begin(), to.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            const double x = pts[size_t(a)].p.x, y = pts[size_t(b)].p.x;
            return x != y ? x < y : a < b;
        });
        auto rank = [&](int i) {
            const Pt& p = pts[size_t(i)];
            return (p.s[0].dim < 0 ? 3 : p.s[0].dim) + (p.s[1].dim < 0 ? 3 : p.s[1].dim);
        };
        auto root = [&](int i) {
            while (to[size_t(i)] != i) i = to[size_t(i)];
            return i;
        };
        bool any = false, more = true;
        // (Again while something merged: two that did not fit may do so now that one of them lies on an edge or corner.)
        for (int round = 0; round < 8 && more; ++round) {
            more = false;
            for (size_t i = 0; i < order.size(); ++i)
                for (size_t j = i + 1; j < order.size() && pts[size_t(order[j])].p.x - pts[size_t(order[i])].p.x <= tol; ++j) {
                    if (pts[size_t(order[i])].p.DistanceTo(pts[size_t(order[j])].p) > tol) continue;
                    int a = root(order[i]), b = root(order[j]);
                    if (a == b) continue;
                    Pt &A = pts[size_t(a)], &B = pts[size_t(b)];
                    if (!fits(0, A.s[0], B.s[0]) || !fits(1, A.s[1], B.s[1])) continue;
                    // A corner stays where it is.
                    const auto corner = [](const Pt& p) { return p.s[0].dim == 0 || p.s[1].dim == 0; };
                    if ((corner(B) && !corner(A)) || (corner(A) == corner(B) && rank(b) < rank(a))) std::swap(a, b);
                    Pt &keep = pts[size_t(a)], &gone = pts[size_t(b)];
                    for (int m = 0; m < 2; ++m)
                        if (gone.s[m].dim >= 0 && (keep.s[m].dim < 0 || gone.s[m].dim < keep.s[m].dim)) {
                            keep.s[m] = gone.s[m];
                            if (keep.s[m].dim == 1) onEdge[m][size_t(keep.s[m].id)].push_back(a);
                        }
                    to[size_t(b)] = a;
                    any = more = true;
                }
        }
        if (!any) return;
        for (int m = 0; m < 2; ++m) {
            for (auto& on : onEdge[m])
                for (int& p : on) p = root(p);
            for (auto& list : segs[m]) {
                for (auto& [p, q] : list) p = root(p), q = root(q);
                list.erase(std::remove_if(list.begin(), list.end(), [](const auto& c) { return c.first == c.second; }), list.end());
            }
        }
        for (int& v : vertexPt)
            if (v >= 0) v = root(v);
        std::unordered_set<std::uint64_t> was;
        was.swap(cuts);
        for (std::uint64_t key : was)
            if (const int p = root(int(key >> 32)), q = root(int(key & 0xffffffffu)); p != q) cuts.insert(pairKey(p, q));
    }

    // ---- cutting each triangle

    void makeChains()
    {
        for (int m = 0; m < 2; ++m) {
            chains[m].assign(M[m].edges.size(), {});
            for (size_t e = 0; e < M[m].edges.size(); ++e) {
                auto& on = onEdge[m][e];
                if (on.empty()) continue;
                std::sort(on.begin(), on.end());
                on.erase(std::unique(on.begin(), on.end()), on.end());
                const int g0 = M[m].edges[e].first, g1 = M[m].edges[e].second;
                const ON_3dPoint p0 = places.at[size_t(g0)];
                const ON_3dVector d = places.at[size_t(g1)] - p0;
                std::sort(on.begin(), on.end(), [&](int x, int y) { return (pts[size_t(x)].p - p0) * d < (pts[size_t(y)].p - p0) * d; });
                auto& c = chains[m][e];
                c.push_back(pointOfVertex(g0));
                for (int p : on)
                    if (p != c.back() && p != vertexPt[size_t(g1)]) c.push_back(p);
                c.push_back(pointOfVertex(g1));
            }
        }
    }

    // The points along edge e of mesh m from global corner `from`.
    std::vector<int> chainFrom(int m, int e, int from)
    {
        std::vector<int> c = chains[m][size_t(e)];
        if (c.empty()) c = {pointOfVertex(M[m].edges[size_t(e)].first), pointOfVertex(M[m].edges[size_t(e)].second)};
        if (M[m].edges[size_t(e)].first != from) std::reverse(c.begin(), c.end());
        return c;
    }

    // Whether point p lies on edge e of mesh m (inside it or at an end).
    bool onEdgeOf(int m, int p, int e) const
    {
        const Simplex& s = pts[size_t(p)].s[m];
        if (s.dim == 1) return s.id == e;
        if (s.dim == 0) return s.id == M[m].edges[size_t(e)].first || s.id == M[m].edges[size_t(e)].second;
        return false;
    }

    void markAlongChain(int m, int e, int p, int q)
    {
        const auto& c = chains[m][size_t(e)];
        auto ip = std::find(c.begin(), c.end(), p), iq = std::find(c.begin(), c.end(), q);
        if (ip == c.end() || iq == c.end()) return;
        if (ip > iq) std::swap(ip, iq);
        for (auto it = ip; it != iq; ++it) cuts.insert(pairKey(*it, *(it + 1)));
    }

    void cutTriangle(int m, int t)
    {
        const Tri& T = M[m].tris[size_t(t)];
        std::vector<int> boundary;
        bool plain = segs[m][size_t(t)].empty();
        for (int k = 0; k < 3; ++k) {
            const std::vector<int> c = chainFrom(m, T.e[size_t(k)], T.v[size_t(k)]);
            plain = plain && c.size() == 2;
            boundary.insert(boundary.end(), c.begin(), c.end() - 1);
        }
        if (plain) {
            subs.push_back({{boundary[0], boundary[1], boundary[2]}, m, t, 0, -1});
            return;
        }
        // Cuts inside the triangle; cuts along its edges only mark the edge's pieces.
        std::vector<std::pair<int, int>> inner;
        for (auto [p, q] : segs[m][size_t(t)]) {
            bool alongEdge = false;
            for (int k = 0; k < 3 && !alongEdge; ++k)
                if (onEdgeOf(m, p, T.e[size_t(k)]) && onEdgeOf(m, q, T.e[size_t(k)])) {
                    alongEdge = true;
                    markAlongChain(m, T.e[size_t(k)], p, q);
                }
            if (!alongEdge) inner.emplace_back(std::min(p, q), std::max(p, q));
        }
        std::sort(inner.begin(), inner.end());
        inner.erase(std::unique(inner.begin(), inner.end()), inner.end());

        // Flat coordinates, the triangle counterclockwise.
        const ON_3dPoint c0 = places.at[size_t(T.v[0])], c1 = places.at[size_t(T.v[1])], c2 = places.at[size_t(T.v[2])];
        const ON_3dVector n = ON_CrossProduct(c1 - c0, c2 - c0);
        int ax = 0;
        for (int k = 1; k < 3; ++k)
            if (std::fabs(n[k]) > std::fabs(n[ax])) ax = k;
        int u = (ax + 1) % 3, v = (ax + 2) % 3;
        if (n[ax] < 0) std::swap(u, v);
        std::vector<int> ids;
        std::unordered_map<int, int> local;
        std::vector<ON_2dPoint> xy;
        auto loc = [&](int p) {
            auto it = local.find(p);
            if (it != local.end()) return it->second;
            const int i = int(ids.size());
            ids.push_back(p);
            xy.emplace_back(pts[size_t(p)].p[u], pts[size_t(p)].p[v]);
            local.emplace(p, i);
            return i;
        };
        std::set<std::pair<int, int>> edges;
        auto addEdge = [&](int a, int b) {
            if (a != b) edges.insert({std::min(a, b), std::max(a, b)});
        };
        for (size_t i = 0; i < boundary.size(); ++i) {
            const int a = loc(boundary[i]), b = loc(boundary[(i + 1) % boundary.size()]);  // numbered in this order on every system
            addEdge(a, b);
        }
        for (auto [p, q] : inner) loc(p), loc(q);
        // A cut passing through another point of this triangle is split there.
        for (auto [p, q] : inner) {
            const int a = loc(p), b = loc(q);
            const ON_2dVector d = xy[size_t(b)] - xy[size_t(a)];
            const double len2 = d * d;
            std::vector<std::pair<double, int>> along{{0.0, a}, {1.0, b}};
            for (int i = 0; i < int(ids.size()); ++i) {
                if (i == a || i == b) continue;
                const ON_2dVector w = xy[size_t(i)] - xy[size_t(a)];
                const double s = (w * d) / len2;
                if (s <= 1e-12 || s >= 1 - 1e-12) continue;
                const double cross = w.x * d.y - w.y * d.x;
                if (cross * cross <= 1e-24 * len2 * len2) along.emplace_back(s, i);
            }
            std::sort(along.begin(), along.end());
            for (size_t i = 0; i + 1 < along.size(); ++i) {
                addEdge(along[i].second, along[i + 1].second);
                if (along.size() > 2) cuts.insert(pairKey(ids[size_t(along[i].second)], ids[size_t(along[i + 1].second)]));
            }
        }
        const int nv = int(ids.size());
        std::vector<std::vector<int>> adj(static_cast<size_t>(nv));
        for (auto [a, b] : edges) adj[size_t(a)].push_back(b), adj[size_t(b)].push_back(a);
        // Loose ends (a cut stopping inside) go.
        {
            std::vector<int> stack;
            for (int i = 0; i < nv; ++i)
                if (adj[size_t(i)].size() == 1) stack.push_back(i);
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                if (adj[size_t(i)].size() != 1) continue;
                const int j = adj[size_t(i)][0];
                adj[size_t(i)].clear();
                auto& aj = adj[size_t(j)];
                aj.erase(std::find(aj.begin(), aj.end(), i));
                if (aj.size() == 1) stack.push_back(j);
            }
        }
        for (int i = 0; i < nv; ++i) {
            auto& a = adj[size_t(i)];
            std::sort(a.begin(), a.end(), [&](int x, int y) {
                const ON_2dVector dx = xy[size_t(x)] - xy[size_t(i)], dy = xy[size_t(y)] - xy[size_t(i)];
                return std::atan2(dx.y, dx.x) < std::atan2(dy.y, dy.x);
            });
        }
        // Pieces of the graph.
        std::vector<int> comp(static_cast<size_t>(nv));
        std::iota(comp.begin(), comp.end(), 0);
        std::function<int(int)> root = [&](int x) { return comp[size_t(x)] == x ? x : comp[size_t(x)] = root(comp[size_t(x)]); };
        for (int i = 0; i < nv; ++i)
            for (int j : adj[size_t(i)]) comp[size_t(root(i))] = root(j);
        // Faces: walk each side of each edge, keeping the face on the left.
        std::vector<std::vector<char>> used(static_cast<size_t>(nv));
        for (int i = 0; i < nv; ++i) used[size_t(i)].assign(adj[size_t(i)].size(), 0);
        struct Cycle {
            std::vector<int> v;
            double area = 0;
            int comp = 0;
        };
        std::vector<Cycle> cycles;
        for (int i = 0; i < nv; ++i)
            for (size_t k = 0; k < adj[size_t(i)].size(); ++k) {
                if (used[size_t(i)][k]) continue;
                Cycle c;
                int a = i;
                size_t ka = k;
                for (int guard = 0; guard < 4 * nv + 8; ++guard) {
                    if (used[size_t(a)][ka]) break;
                    used[size_t(a)][ka] = 1;
                    c.v.push_back(a);
                    const int b = adj[size_t(a)][ka];
                    const auto& ab = adj[size_t(b)];
                    const size_t back = size_t(std::find(ab.begin(), ab.end(), a) - ab.begin());
                    const size_t next = (back + ab.size() - 1) % ab.size();
                    a = b;
                    ka = next;
                }
                for (size_t j = 0; j < c.v.size(); ++j) {
                    const ON_2dPoint &p = xy[size_t(c.v[j])], &q = xy[size_t(c.v[(j + 1) % c.v.size()])];
                    c.area += p.x * q.y - p.y * q.x;
                }
                c.area /= 2;
                c.comp = root(c.v[0]);
                cycles.push_back(std::move(c));
            }
        const int outerComp = root(loc(boundary[0]));
        auto inside = [&](const ON_2dPoint& p, const std::vector<int>& poly) {
            bool in = false;
            for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
                const ON_2dPoint &a = xy[size_t(poly[i])], &b = xy[size_t(poly[j])];
                if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
            }
            return in;
        };
        std::vector<std::vector<int>> holesOf(cycles.size());
        for (size_t h = 0; h < cycles.size(); ++h) {
            if (cycles[h].area >= 0 || cycles[h].comp == outerComp) continue;
            int best = -1;
            for (size_t f = 0; f < cycles.size(); ++f) {
                if (cycles[f].area <= 0 || cycles[f].comp == cycles[h].comp) continue;
                if (!inside(xy[size_t(cycles[h].v[0])], cycles[f].v)) continue;
                if (best < 0 || cycles[f].area < cycles[size_t(best)].area) best = int(f);
            }
            if (best >= 0) holesOf[size_t(best)].push_back(int(h));
        }
        std::map<std::pair<double, double>, int> at;
        for (int i = 0; i < nv; ++i) at.emplace(std::make_pair(xy[size_t(i)].x, xy[size_t(i)].y), i);
        for (size_t f = 0; f < cycles.size(); ++f) {
            const Cycle& c = cycles[f];
            if (c.area <= 0) continue;
            if (c.v.size() == 3 && holesOf[f].empty()) {
                subs.push_back({{ids[size_t(c.v[0])], ids[size_t(c.v[1])], ids[size_t(c.v[2])]}, m, t, 0, -1});
                continue;
            }
            std::vector<ON_2dPoint> outer;
            for (int i : c.v) outer.push_back(xy[size_t(i)]);
            std::vector<std::vector<ON_2dPoint>> holes;
            for (int h : holesOf[f]) {
                std::vector<ON_2dPoint> hole;
                for (int i : cycles[size_t(h)].v) hole.push_back(xy[size_t(i)]);
                holes.push_back(std::move(hole));
            }
            std::vector<ON_2dPoint> used2;
            const auto tris = triangulatePolygon(outer, holes, used2);
            double got = 0, want = c.area;
            for (int h : holesOf[f]) want += cycles[size_t(h)].area;
            for (const auto& tr : tris) {
                std::array<int, 3> p{};
                bool ok = true;
                for (int k = 0; k < 3; ++k) {
                    auto it = at.find({used2[size_t(tr[size_t(k)])].x, used2[size_t(tr[size_t(k)])].y});
                    if (it == at.end()) ok = false;
                    else p[size_t(k)] = ids[size_t(it->second)];
                }
                if (!ok || p[0] == p[1] || p[1] == p[2] || p[0] == p[2]) continue;
                const ON_2dPoint &a = used2[size_t(tr[0])], &b = used2[size_t(tr[1])], &d = used2[size_t(tr[2])];
                got += ((b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x)) / 2;
                subs.push_back({p, m, t, 0, -1});
            }
            if (std::fabs(got - want) > 1e-6 * std::fabs(want) + 1e-300) ++lostFaces;
        }
    }

    // ---- inside or outside

    void classify(bool classifySecond)
    {
        // Pieces lying on a triangle of the other mesh, and which way they face it.
        for (SubTri& s : subs) {
            const auto& others = cop[s.m][size_t(s.t)];
            if (others.empty()) continue;
            const ON_3dPoint c = (pts[size_t(s.p[0])].p + pts[size_t(s.p[1])].p + pts[size_t(s.p[2])].p) / 3;
            const Tri& T = M[s.m].tris[size_t(s.t)];
            const ON_3dVector n = ON_CrossProduct(places.at[size_t(T.v[1])] - places.at[size_t(T.v[0])],
                                                  places.at[size_t(T.v[2])] - places.at[size_t(T.v[0])]);
            int ax = 0;
            for (int k = 1; k < 3; ++k)
                if (std::fabs(n[k]) > std::fabs(n[ax])) ax = k;
            const int u = (ax + 1) % 3, v = (ax + 2) % 3;
            for (int o : others) {
                const Tri& O = M[1 - s.m].tris[size_t(o)];
                ON_2dPoint q[3];
                for (int k = 0; k < 3; ++k) q[k] = ON_2dPoint(places.at[size_t(O.v[size_t(k)])][u], places.at[size_t(O.v[size_t(k)])][v]);
                const ON_2dPoint p(c[u], c[v]);
                auto cr = [](const ON_2dPoint& a, const ON_2dPoint& b, const ON_2dPoint& x) {
                    return (b.x - a.x) * (x.y - a.y) - (b.y - a.y) * (x.x - a.x);
                };
                const double whole = cr(q[0], q[1], q[2]);
                const double w0 = cr(q[0], q[1], p) / whole, w1 = cr(q[1], q[2], p) / whole, w2 = cr(q[2], q[0], p) / whole;
                if (w0 >= -1e-12 && w1 >= -1e-12 && w2 >= -1e-12) {
                    const ON_3dVector no = ON_CrossProduct(places.at[size_t(O.v[1])] - places.at[size_t(O.v[0])],
                                                           places.at[size_t(O.v[2])] - places.at[size_t(O.v[0])]);
                    s.on = n * no > 0 ? 1 : 2;
                    break;
                }
            }
        }
        // Regions: pieces joined across edges that are not cuts.
        std::unordered_map<std::uint64_t, std::vector<int>> byEdge;
        byEdge.reserve(subs.size() * 2);
        for (size_t i = 0; i < subs.size(); ++i) {
            if (subs[i].on) continue;
            for (int k = 0; k < 3; ++k) {
                const std::uint64_t key = pairKey(subs[i].p[size_t(k)], subs[i].p[size_t((k + 1) % 3)]);
                if (!cuts.count(key)) byEdge[key].push_back(int(i));
            }
        }
        int regions = 0;
        std::vector<std::vector<int>> members;
        for (size_t i = 0; i < subs.size(); ++i) {
            if (subs[i].on || subs[i].region >= 0) continue;
            const int r = regions++;
            members.emplace_back();
            std::vector<int> stack{int(i)};
            subs[i].region = r;
            while (!stack.empty()) {
                const int s = stack.back();
                stack.pop_back();
                members.back().push_back(s);
                for (int k = 0; k < 3; ++k) {
                    const std::uint64_t key = pairKey(subs[size_t(s)].p[size_t(k)], subs[size_t(s)].p[size_t((k + 1) % 3)]);
                    auto it = byEdge.find(key);
                    if (it == byEdge.end()) continue;
                    for (int o : it->second)
                        if (subs[size_t(o)].region < 0 && subs[size_t(o)].m == subs[size_t(s)].m) {
                            subs[size_t(o)].region = r;
                            stack.push_back(o);
                        }
                }
            }
        }
        regionClass.assign(size_t(regions), Out);
        for (int r = 0; r < regions; ++r) {
            const int m = subs[size_t(members[size_t(r)][0])].m;
            if (m == 1 && !classifySecond) continue;
            // The largest pieces' middles; the one the winding number is surest about decides.
            auto& mem = members[size_t(r)];
            auto area = [&](int s) {
                const auto& p = subs[size_t(s)].p;
                return ON_CrossProduct(pts[size_t(p[1])].p - pts[size_t(p[0])].p, pts[size_t(p[2])].p - pts[size_t(p[0])].p).Length();
            };
            const size_t tries = std::min<size_t>(3, mem.size());
            std::partial_sort(mem.begin(), mem.begin() + long(tries), mem.end(), [&](int a, int b) { return area(a) > area(b); });
            double best = 0.5, w = 0;
            for (size_t i = 0; i < tries; ++i) {
                const auto& p = subs[size_t(mem[i])].p;
                const ON_3dPoint c = (pts[size_t(p[0])].p + pts[size_t(p[1])].p + pts[size_t(p[2])].p) / 3;
                const double wi = windingNumber(M[1 - m], places.at, c);
                if (std::fabs(wi - 0.5) > std::fabs(best - 0.5) || i == 0) best = wi, w = wi;
            }
            regionClass[size_t(r)] = w > 0.5 ? In : Out;
        }
    }

    Class classOf(const SubTri& s) const
    {
        if (s.on == 1) return OnSame;
        if (s.on == 2) return OnOpposite;
        return Class(regionClass[size_t(s.region)]);
    }

    // ---- the result

    struct Face {
        std::array<int, 3> p;
        int m;
    };

    bool inputSharp(int m, int p, int q) const
    {
        const Simplex &a = pts[size_t(p)].s[m], &b = pts[size_t(q)].s[m];
        int e = -1;
        if (a.dim == 1) e = a.id;
        else if (b.dim == 1) e = b.id;
        else if (a.dim == 0 && b.dim == 0) {
            auto it = M[m].edgeOf.find(pairKey(a.id, b.id));
            if (it != M[m].edgeOf.end()) e = it->second;
        }
        if (e < 0 || !onEdgeOf(m, p, e) || !onEdgeOf(m, q, e)) return false;
        return M[m].sharp[size_t(e)] != 0;
    }

    // Batch 32A (docs/commands/ai_native_features.md): faces with no area out of the cut (a cut running along the
    // input's own edges and vertices: a split on a ring of vertices) are taken out. A face whose corners lie on one
    // line, one between the other two, is dropped and the face across its long edge split at that middle corner, so
    // the edges still pair up and a closed result stays closed; a face with a corner twice is dropped.
    std::vector<Face> withoutSlivers(std::vector<Face> faces) const
    {
        auto at = [&](int i) -> const ON_3dPoint& { return pts[size_t(i)].p; };
        // Corners at one place (an input vertex and a cut point worked out a hair away from it) become one corner.
        ON_BoundingBox box;
        for (const Face& f : faces)
            for (int k : f.p) box.Set(at(k), true);
        const double eps = 1e-9 * std::max(box.IsValid() ? box.Diagonal().Length() : 1.0, 1e-9);
        std::unordered_map<int, int> same;
        std::function<int(int)> root = [&](int x) {
            auto it = same.find(x);
            if (it == same.end() || it->second == x) return x;
            return it->second = root(it->second);
        };
        for (const Face& f : faces)
            for (int k = 0; k < 3; ++k) {
                const int u = f.p[size_t(k)], v = f.p[size_t((k + 1) % 3)];
                if (u != v && at(u).DistanceTo(at(v)) <= eps) {
                    const int ru = root(u), rv = root(v);
                    if (ru != rv) same[std::max(ru, rv)] = std::min(ru, rv);
                }
            }
        if (!same.empty())
            for (Face& f : faces)
                for (int& k : f.p) k = root(k);
        // The faces are looked at in order, the first fixable one fixed, and then the first again (a fix can make an
        // earlier face fixable). Done with a list of the ones left to look at and the faces kept by their directed
        // edges, not by going over all of them after every fix: a coarse mesh of a solid with a thousand faces had tens of
        // thousands, and each move of the mouse while drawing a cut took seconds. Same faces, same order as before.
        auto edgeKey = [](int a, int b) { return (std::uint64_t(std::uint32_t(a)) << 32) | std::uint32_t(b); };
        std::vector<char> alive(faces.size(), 1);
        std::unordered_map<std::uint64_t, std::set<size_t>> byEdge;
        auto edgesOf = [&](size_t f, bool add) {
            const auto& p = faces[f].p;
            for (int j = 0; j < 3; ++j) {
                const std::uint64_t k = edgeKey(p[size_t(j)], p[size_t((j + 1) % 3)]);
                if (add) byEdge[k].insert(f);
                else if (auto it = byEdge.find(k); it != byEdge.end()) {
                    it->second.erase(f);
                    if (it->second.empty()) byEdge.erase(it);
                }
            }
        };
        for (size_t f = 0; f < faces.size(); ++f) edgesOf(f, true);
        std::set<size_t> toLook, waiting;  // waiting: looked at, could not be fixed as things stood
        for (size_t f = 0; f < faces.size(); ++f) toLook.insert(f);
        size_t fixes = 0;
        const size_t maxFixes = 4 * faces.size() + 16;
        while (!toLook.empty() && fixes < maxFixes) {
            const size_t f = *toLook.begin();
            toLook.erase(toLook.begin());
            if (!alive[f]) continue;
            const auto p = faces[f].p;
            auto changedNow = [&] {
                ++fixes;
                toLook.insert(waiting.begin(), waiting.end());  // as when all were looked at again from the first
                waiting.clear();
            };
            if (p[0] == p[1] || p[1] == p[2] || p[2] == p[0]) {
                edgesOf(f, false);
                alive[f] = 0;
                changedNow();
                continue;
            }
            // On one line: exactly, or so nearly (its height under a millionth of its longest side, as cut points
            // worked out in doubles land) that it has no area to speak of.
            {
                const ON_3dPoint &x = at(p[0]), &y = at(p[1]), &z = at(p[2]);
                const double longest = std::max({x.DistanceTo(y), y.DistanceTo(z), z.DistanceTo(x)});
                const double twiceArea = ON_CrossProduct(y - x, z - x).Length();
                if (!collinear(x, y, z) && !(longest > 0 && twiceArea <= 1e-6 * longest * longest)) continue;
            }
            // The middle corner c; the long edge a -> b in the face's own direction.
            int k = 0;
            for (int j = 0; j < 3; ++j) {
                const ON_3dPoint &x = at(p[size_t(j)]), &y = at(p[size_t((j + 1) % 3)]), &z = at(p[size_t((j + 2) % 3)]);
                if ((x - z) * (y - z) <= 0) k = (j + 2) % 3;  // z between x and y
            }
            const int c = p[size_t(k)], a = p[size_t((k + 1) % 3)], b = p[size_t((k + 2) % 3)];
            // The face across a -> b has b -> a: the first such (by its place), as the search through all of them found.
            size_t g = faces.size();
            int d = -1;
            if (auto it = byEdge.find(edgeKey(b, a)); it != byEdge.end())
                for (size_t h : it->second) {
                    if (h == f || faces[h].m < 0) continue;
                    const auto q = faces[h].p;
                    for (int j = 0; j < 3; ++j)
                        if (q[size_t(j)] == b && q[size_t((j + 1) % 3)] == a) d = q[size_t((j + 2) % 3)];
                    g = h;
                    break;
                }
            if (g == faces.size() || d == c) {  // an open edge: leave it
                waiting.insert(f);
                continue;
            }
            const int m = faces[g].m;
            edgesOf(g, false);
            faces[g].p = {b, c, d};
            edgesOf(g, true);
            edgesOf(f, false);
            alive[f] = 0;
            faces.push_back({{c, a, d}, m});
            alive.push_back(1);
            edgesOf(faces.size() - 1, true);
            changedNow();
            toLook.insert(g);
            toLook.insert(faces.size() - 1);
        }
        std::vector<Face> kept;
        kept.reserve(faces.size());
        for (size_t f = 0; f < faces.size(); ++f)
            if (alive[f]) kept.push_back(faces[f]);
        faces = std::move(kept);
        return faces;
    }

    ON_Mesh build(const std::vector<Face>& input) const
    {
        ON_Mesh out;
        const std::vector<Face> faces = withoutSlivers(input);
        if (faces.empty()) return out;
        std::vector<ON_3dVector> fn(faces.size());
        for (size_t f = 0; f < faces.size(); ++f) {
            const auto& p = faces[f].p;
            fn[f] = ON_CrossProduct(pts[size_t(p[1])].p - pts[size_t(p[0])].p, pts[size_t(p[2])].p - pts[size_t(p[0])].p);
        }
        std::unordered_map<std::uint64_t, std::vector<std::pair<int, int>>> byEdge;  // (face, corner of the edge's start)
        for (size_t f = 0; f < faces.size(); ++f)
            for (int k = 0; k < 3; ++k) byEdge[pairKey(faces[f].p[size_t(k)], faces[f].p[size_t((k + 1) % 3)])].emplace_back(int(f), k);
        // Corners joined across smooth edges share a vertex.
        std::vector<int> parent(faces.size() * 3);
        std::iota(parent.begin(), parent.end(), 0);
        std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
        auto join = [&](int a, int b) { parent[size_t(root(a))] = root(b); };
        const double cosSharp = std::cos(ON_PI / 180.0);
        for (auto& [key, list] : byEdge) {
            if (list.size() != 2) continue;
            const auto [f1, k1] = list[0];
            const auto [f2, k2] = list[1];
            const int p = faces[size_t(f1)].p[size_t(k1)], q = faces[size_t(f1)].p[size_t((k1 + 1) % 3)];
            ON_3dVector n1 = fn[size_t(f1)], n2 = fn[size_t(f2)];
            n1.Unitize();
            n2.Unitize();
            const bool bent = n1 * n2 < cosSharp;
            const bool sharp = bent && (cuts.count(key) || inputSharp(faces[size_t(f1)].m, p, q) || inputSharp(faces[size_t(f2)].m, p, q) ||
                                        faces[size_t(f1)].m != faces[size_t(f2)].m);
            if (sharp) continue;
            auto corner = [&](int f, int pt) {
                for (int k = 0; k < 3; ++k)
                    if (faces[size_t(f)].p[size_t(k)] == pt) return f * 3 + k;
                return f * 3;
            };
            join(corner(f1, p), corner(f2, p));
            join(corner(f1, q), corner(f2, q));
        }
        std::unordered_map<int, int> vertexOfRoot;
        std::vector<ON_3dVector> normals;
        std::vector<int> cornerVertex(faces.size() * 3);
        for (size_t c = 0; c < cornerVertex.size(); ++c) {
            const int r = root(int(c));
            auto it = vertexOfRoot.find(r);
            int v;
            if (it == vertexOfRoot.end()) {
                v = out.VertexCount();
                out.SetVertex(v, pts[size_t(faces[c / 3].p[c % 3])].p);
                normals.push_back(ON_3dVector::ZeroVector);
                vertexOfRoot.emplace(r, v);
            } else {
                v = it->second;
            }
            cornerVertex[c] = v;
            normals[size_t(v)] += fn[c / 3];
        }
        for (size_t f = 0; f < faces.size(); ++f) {
            ON_MeshFace F;
            F.vi[0] = cornerVertex[f * 3], F.vi[1] = cornerVertex[f * 3 + 1], F.vi[2] = F.vi[3] = cornerVertex[f * 3 + 2];
            out.m_F.Append(F);
        }
        out.m_N.SetCount(0);
        for (ON_3dVector n : normals) {
            n.Unitize();
            out.m_N.Append(ON_3fVector(n));
        }
        out.ComputeFaceNormals();
        return out;
    }

    // Faces split into pieces connected through shared points.
    static std::vector<std::vector<Face>> pieces(const std::vector<Face>& faces)
    {
        std::unordered_map<int, int> parent;
        std::function<int(int)> root = [&](int x) {
            auto it = parent.find(x);
            if (it == parent.end() || it->second == x) return x;
            return it->second = root(it->second);
        };
        for (const Face& f : faces)
            for (int k = 0; k < 3; ++k) {
                parent.emplace(f.p[size_t(k)], f.p[size_t(k)]);
                if (k) parent[root(f.p[0])] = root(f.p[size_t(k)]);
            }
        std::map<int, std::vector<Face>> by;
        for (const Face& f : faces) by[root(f.p[0])].push_back(f);
        std::vector<std::vector<Face>> out;
        for (auto& [r, list] : by) out.push_back(std::move(list));
        return out;
    }

    void run(bool classifySecond)
    {
        intersect();
        mergeClose();
        makeChains();
        for (int m = 0; m < 2; ++m)
            for (size_t t = 0; t < M[m].tris.size(); ++t) cutTriangle(m, int(t));
        classify(classifySecond);
    }

    // keep(m, class): 0 drop, 1 keep, -1 keep turned over
    template <class Keep>
    std::vector<Face> select(Keep keep) const
    {
        std::vector<Face> faces;
        for (const SubTri& s : subs) {
            const int k = keep(s.m, classOf(s));
            if (!k) continue;
            Face f{s.p, s.m};
            if (k < 0) std::swap(f.p[1], f.p[2]);
            faces.push_back(f);
        }
        return faces;
    }
};

int keepFor(MeshBoolOp op, int m, Class c)
{
    switch (op) {
    case MeshBoolOp::Union: return m == 0 ? (c == Out || c == OnSame) : c == Out;
    case MeshBoolOp::Intersection: return m == 0 ? (c == In || c == OnSame) : c == In;
    case MeshBoolOp::Difference: return m == 0 ? (c == Out || c == OnOpposite) : (c == In ? -1 : 0);
    }
    return 0;
}

}  // namespace

int meshOpenings(const ON_Mesh& m) { return int(meshHoles(m).size()); }

namespace {
// Batch 32A: a cut running exactly along the inputs' own vertices can leave a face or two of a closed result
// unplaced (a triangle of the cap on a sphere split at its equator). Openings of a few edges in what should be closed
// are filled flat (they lie in the cut).
void closeSmallGaps(ON_Mesh& m)
{
    bool any = false;
    for (const MeshHole& h : meshHoles(m))
        if (h.vertices.size() <= 6 && fillMeshHole(m, h) > 0) any = true;
    if (any) m.Compact();
}
}  // namespace

namespace {

// The mesh with its points on a grid of a millionth of a millionth of the two meshes' size (exact in binary).
ON_Mesh onFineGrid(const ON_Mesh& m, double step)
{
    ON_Mesh out(m);
    const bool doubles = m.HasDoublePrecisionVertices();
    for (int i = 0; i < out.VertexCount(); ++i) {
        ON_3dPoint p = vertexOf(m, i);
        for (int k = 0; k < 3; ++k) p[k] = std::round(p[k] / step) * step;
        if (doubles) out.m_dV[i] = p;
        out.m_V[i] = ON_3fPoint(p);
    }
    return out;
}

double gridStep(const ON_Mesh& a, const ON_Mesh& b)
{
    ON_BoundingBox box = a.BoundingBox();
    box.Union(b.BoundingBox());
    const double size = box.Diagonal().Length() + box.m_min.MaximumCoordinate() + box.m_max.MaximumCoordinate();
    return size > 0 && std::isfinite(size) ? std::exp2(std::floor(std::log2(1e-12 * size))) : 0;
}

MeshBooleanResult booleanOnce(const ON_Mesh& a, const ON_Mesh& b, MeshBoolOp op, bool& whole, bool evenFlat)
{
    MeshBooleanResult r;
    Engine e;
    e.load(a, b, false);
    e.run(true);
    r.met = e.met;
    r.lostFaces = e.lostFaces;
    const auto faces = e.select([&](int m, Class c) { return keepFor(op, m, c); });
    ON_Mesh out = e.build(faces);
    const bool solids = a.IsClosed() && b.IsClosed();
    whole = e.lostFaces == 0 && (!solids || out.FaceCount() == 0 || out.IsClosed());
    if (solids && !out.IsClosed()) closeSmallGaps(out);
    // Card 58H: the flat faces round the cut meshed again without the spiky triangles where the inputs' facets met.
    if (evenFlat && out.FaceCount() > 0 && !std::getenv("DN_MESHBOOL_NO_EVEN")) r.evenRegions = evenFlatRegions(out, 15, {&a, &b}).regions;  // (the variable: for before pictures)
    if (out.FaceCount() > 0) r.meshes.push_back(std::move(out));
    return r;
}

}  // namespace

MeshBooleanResult meshBoolean(const ON_Mesh& a, const ON_Mesh& b, MeshBoolOp op, bool evenFlat)
{
    bool whole = false;
    MeshBooleanResult r = booleanOnce(a, b, op, whole, evenFlat);
    if (whole) return r;
    // Faces lying a last digit off one another (a box's side through a ball's own points) can still cross in a way that
    // leaves a gap: once more with both on one fine grid, where what nearly meets meets.
    if (const double step = gridStep(a, b); step > 0) {
        bool better = false;
        MeshBooleanResult again = booleanOnce(onFineGrid(a, step), onFineGrid(b, step), op, better, evenFlat);
        if (better) return again;
    }
    return r;
}

MeshBooleanResult meshBooleanSets(const std::vector<const ON_Mesh*>& first, const std::vector<const ON_Mesh*>& second, MeshBoolOp op,
                                  bool evenFlat, const std::function<bool(double)>& progress)
{
    MeshBooleanResult r;
    // One step a pair cut; `progress` false stops the work: nothing made, error "Cancelled.".
    size_t steps = 0, step = 0;
    if (op == MeshBoolOp::Difference) steps = first.size() * second.size();
    else steps = first.size() + second.size();
    bool stopped = false;
    auto tick = [&] {
        ++step;
        if (!stopped && progress && !progress(std::min(0.999, double(step) / double(std::max<size_t>(steps, 1))))) stopped = true;
        return !stopped;
    };
    auto cancelled = [&] {
        MeshBooleanResult c;
        c.error = "Cancelled.";
        return c;
    };
    if (progress && !progress(0)) return cancelled();
    auto unionOf = [&](const std::vector<const ON_Mesh*>& set, ON_Mesh& acc) {
        if (set.empty()) return false;
        acc = *set[0];
        for (size_t i = 1; i < set.size(); ++i) {
            MeshBooleanResult s = meshBoolean(acc, *set[i], MeshBoolOp::Union, evenFlat);
            r.met = r.met || s.met;
            r.lostFaces += s.lostFaces;
            acc = s.meshes.empty() ? ON_Mesh() : s.meshes[0];
            if (!tick()) return false;
        }
        return true;
    };
    if (op == MeshBoolOp::Union) {
        std::vector<const ON_Mesh*> all = first;
        all.insert(all.end(), second.begin(), second.end());
        ON_Mesh acc;
        const bool ok = unionOf(all, acc);
        if (stopped) return cancelled();
        if (ok && acc.FaceCount()) r.meshes.push_back(std::move(acc));
        return r;
    }
    if (op == MeshBoolOp::Intersection) {
        ON_Mesh a, b;
        if (!unionOf(first, a) || !unionOf(second, b)) return stopped ? cancelled() : r;
        MeshBooleanResult s = meshBoolean(a, b, MeshBoolOp::Intersection, evenFlat);
        r.met = r.met || s.met;
        r.lostFaces += s.lostFaces;
        r.meshes = std::move(s.meshes);
        return r;
    }
    for (const ON_Mesh* a : first) {
        ON_Mesh acc = *a;
        for (const ON_Mesh* b : second) {
            if (acc.FaceCount() == 0) break;
            MeshBooleanResult s = meshBoolean(acc, *b, MeshBoolOp::Difference, evenFlat);
            r.met = r.met || s.met;
            r.lostFaces += s.lostFaces;
            acc = s.meshes.empty() ? ON_Mesh() : s.meshes[0];
            if (!tick()) return cancelled();
        }
        if (acc.FaceCount()) r.meshes.push_back(std::move(acc));
    }
    return r;
}

MeshBooleanResult meshSplit(const ON_Mesh& a, const ON_Mesh& cutter)
{
    MeshBooleanResult r;
    Engine e;
    e.closed[0] = meshOpenings(a) == 0;
    e.load(a, cutter, true);
    e.run(e.closed[0]);
    r.met = e.met;
    r.lostFaces = e.lostFaces;
    if (!e.met) return r;
    std::vector<std::vector<Engine::Face>> parts;
    if (e.closed[0]) {
        parts.push_back(e.select([](int m, Class c) { return keepFor(MeshBoolOp::Intersection, m, c); }));
        parts.push_back(e.select([](int m, Class c) { return keepFor(MeshBoolOp::Difference, m, c); }));
    } else {
        parts.push_back(e.select([](int m, Class c) { return int(m == 0 && c != Out); }));
        parts.push_back(e.select([](int m, Class c) { return int(m == 0 && c == Out); }));
    }
    for (const auto& part : parts)
        for (const auto& piece : Engine::pieces(part)) {
            ON_Mesh m = e.build(piece);
            if (e.closed[0] && cutter.IsClosed() && !m.IsClosed()) closeSmallGaps(m);
            if (m.FaceCount()) r.meshes.push_back(std::move(m));
        }
    return r;
}

MeshBooleanResult meshCut(const ON_Mesh& a, const ON_Mesh& cutter)
{
    // docs/commands/mesh_reduce_trim.md (MeshSplit, MeshTrim): only `a` is cut, so the cutter may be open (a plane). The
    // pieces are the faces of `a` that hang together across edges that are not on a cut line.
    MeshBooleanResult r;
    Engine e;
    e.closed[0] = false;
    e.closed[1] = meshOpenings(cutter) == 0;
    e.load(a, cutter, true);
    e.intersect();
    e.mergeClose();
    e.makeChains();
    for (size_t t = 0; t < e.M[0].tris.size(); ++t) e.cutTriangle(0, int(t));
    r.met = e.met;
    r.lostFaces = e.lostFaces;
    if (!e.met) return r;
    std::vector<Engine::Face> faces;
    for (const SubTri& s : e.subs)
        if (s.m == 0) faces.push_back({s.p, 0});
    std::vector<int> parent(faces.size());
    std::iota(parent.begin(), parent.end(), 0);
    std::function<int(int)> root = [&](int x) { return parent[size_t(x)] == x ? x : parent[size_t(x)] = root(parent[size_t(x)]); };
    std::unordered_map<std::uint64_t, int> firstOnEdge;
    for (size_t f = 0; f < faces.size(); ++f)
        for (int k = 0; k < 3; ++k) {
            const std::uint64_t key = pairKey(faces[f].p[size_t(k)], faces[f].p[size_t((k + 1) % 3)]);
            if (e.cuts.count(key)) continue;
            auto [it, fresh] = firstOnEdge.emplace(key, int(f));
            if (!fresh) parent[size_t(root(int(f)))] = root(it->second);
        }
    std::map<int, std::vector<Engine::Face>> groups;
    for (size_t f = 0; f < faces.size(); ++f) groups[root(int(f))].push_back(faces[f]);
    for (auto& [g, list] : groups) {
        ON_Mesh m = e.build(list);
        if (m.FaceCount()) r.meshes.push_back(std::move(m));
    }
    return r;
}

}  // namespace dn
