// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 63B: the cloth solve (core/Cloth.h).
#include "core/Cloth.h"
#include "core/ClothOut.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <unordered_map>

#include "core/CurveMath.h"
#include "core/Fabric.h"
#include "core/Meshing.h"
#include "core/MoreIntersect.h"
#include "core/Sdf.h"
#include "core/SubD.h"

namespace dn {

namespace ph = nodes::physics;

namespace {

// ---- 2D helpers -----------------------------------------------------------------------------------------------------------

bool insidePolygon(const std::vector<ON_2dPoint>& l, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) {
        const ON_2dPoint &a = l[i], &b = l[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

double segmentDistance(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector ab = b - a;
    const double ll = ab * ab;
    const double t = ll > 0 ? std::clamp((p - a) * ab / ll, 0.0, 1.0) : 0.0;
    return p.DistanceTo(a + t * ab);
}

double polygonDistance(const std::vector<ON_2dPoint>& l, const ON_2dPoint& p)
{
    double best = 1e300;
    for (size_t i = 0; i < l.size(); ++i) best = std::min(best, segmentDistance(p, l[i], l[(i + 1) % l.size()]));
    return best;
}

double polygonArea(const std::vector<ON_2dPoint>& l)
{
    double a = 0;
    for (size_t i = 0; i < l.size(); ++i) {
        const ON_2dPoint &p = l[i], &q = l[(i + 1) % l.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

std::uint64_t edgeKey(int a, int b) { return a < b ? (std::uint64_t(a) << 32) | std::uint32_t(b) : (std::uint64_t(b) << 32) | std::uint32_t(a); }

// The triangulation of an outline (points in order, any way round) with a lattice inside, the Balloon (Inflate) way:
// lattice points `cell` apart (rows offset half a cell), kept 0.55 cell inside; Delaunay; an outline edge that did not come
// out as a triangle edge has the lattice points near it taken out and it is done again; as a last resort it is cut in two
// (as Inflate does). `owner[i]` is carried along for each outline point (a cut point gets its first end's) and
// `fraction[i]` too (a cut point the middle). Gives the points (outline first, in its order, either way round) and the
// triangles counter-clockwise.
struct Outline2D {
    std::vector<ON_2dPoint> pts;
    std::vector<int> owner;
    std::vector<double> fraction;
};
bool triangulate(Outline2D& o, double cell, std::vector<ON_2dPoint>& out, std::vector<std::array<int, 3>>& tris, std::string* why)
{
    if (o.pts.size() < 3) {
        if (why) *why = "the outline has fewer than three points";
        return false;
    }
    // The outline's order is kept as it is (its segments follow it); the triangles are made counter-clockwise below.
    std::vector<ON_2dPoint> inner;
    ON_BoundingBox box;
    for (const ON_2dPoint& p : o.pts) box.Set(ON_3dPoint(p.x, p.y, 0), box.IsValid());
    const double dy = cell * 0.8660254037844386;
    int row = 0;
    // A small fixed jitter (2% of a cell): a perfectly regular lattice beside the evenly spaced outline makes the shared
    // Delaunay (Meshing.cpp) fall over on its many near-cocircular points.
    std::uint32_t seed = 0x2545F491u;
    auto jitter = [&] {
        seed = seed * 1664525u + 1013904223u;
        return (double(seed >> 8) / double(1u << 24) - 0.5) * 0.04 * cell;
    };
    for (double y = box.m_min.y + 0.5 * dy; y < box.m_max.y; y += dy, ++row)
        for (double x = box.m_min.x + (row % 2 ? 0.5 * cell : 0.0) + 0.25 * cell; x < box.m_max.x; x += cell) {
            const ON_2dPoint p{x + jitter(), y + jitter()};
            if (insidePolygon(o.pts, p) && polygonDistance(o.pts, p) > 0.55 * cell) inner.push_back(p);
        }
    for (int attempt = 0;; ++attempt) {
        std::vector<ON_2dPoint> pts = o.pts;
        const int nb = int(pts.size());
        pts.insert(pts.end(), inner.begin(), inner.end());
        std::vector<int> used;
        const auto all = delaunayTriangles(pts, &used);
        tris.clear();
        std::set<std::uint64_t> edges;
        for (auto t : all) {
            for (int& v : t) v = used[size_t(v)];
            if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
            const ON_2dPoint &a = pts[size_t(t[0])], &b = pts[size_t(t[1])], &c = pts[size_t(t[2])];
            const double ar = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
            if (std::abs(ar) < 1e-12 * cell * cell) continue;
            if (ar < 0) std::swap(t[1], t[2]);
            if (!insidePolygon(o.pts, ON_2dPoint((a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3))) continue;
            tris.push_back(t);
            for (int k = 0; k < 3; ++k) edges.insert(edgeKey(t[size_t(k)], t[size_t((k + 1) % 3)]));
        }
        std::vector<int> missing;
        for (int i = 0; i < nb; ++i)
            if (!edges.count(edgeKey(i, (i + 1) % nb))) missing.push_back(i);
        if (missing.empty()) {
            out = std::move(pts);
            return !tris.empty();
        }
        if (attempt >= 10) {
            if (why) *why = "the outline could not be meshed (it may cross itself)";
            return false;
        }
        if (attempt < 5) {
            // Lattice points near a missing edge taken out.
            size_t before = inner.size();
            for (int i : missing) {
                const ON_2dPoint &a = o.pts[size_t(i)], &b = o.pts[size_t((i + 1) % nb)];
                const double r = std::max(0.75 * a.DistanceTo(b), 0.6 * cell) * (1 + 0.25 * attempt);
                std::erase_if(inner, [&](const ON_2dPoint& p) { return segmentDistance(p, a, b) < r; });
            }
            if (inner.size() < before) continue;
        }
        // Cut in two (Inflate's way).
        Outline2D next;
        std::set<int> cut(missing.begin(), missing.end());
        for (int i = 0; i < nb; ++i) {
            next.pts.push_back(o.pts[size_t(i)]), next.owner.push_back(o.owner[size_t(i)]), next.fraction.push_back(o.fraction[size_t(i)]);
            if (cut.count(i)) {
                const int j = (i + 1) % nb;
                next.pts.push_back(0.5 * (o.pts[size_t(i)] + o.pts[size_t(j)]));
                next.owner.push_back(o.owner[size_t(i)]);
                // The middle of the segment's fraction (the next point may start the next segment: its fraction is 0 there).
                const double fj = o.owner[size_t(j)] == o.owner[size_t(i)] ? o.fraction[size_t(j)] : 1.0;
                next.fraction.push_back(0.5 * (o.fraction[size_t(i)] + fj));
            }
        }
        o = std::move(next);
        std::erase_if(inner, [&](const ON_2dPoint& p) { return polygonDistance(o.pts, p) <= 0.3 * cell; });
    }
}

// The plane a piece's curve lies in, its axes the piece frame's where they lie in it, z the frame's way.
ON_Plane flatPlane(const ON_Curve& c, const ON_Plane& frame)
{
    ON_Plane pl;
    if (!c.IsPlanar(&pl, 1e-6)) pl = frame;
    ON_3dVector z = pl.zaxis;
    if (z * frame.zaxis < 0) z = -z;
    ON_3dVector x = frame.xaxis - z * (frame.xaxis * z);
    if (!x.Unitize()) x.PerpendicularTo(z), x.Unitize();
    ON_Plane out(pl.origin, x, ON_CrossProduct(z, x));
    out.UpdateEquation();
    return out;
}

double weinkleStep(double span, double area, double density)
{
    // WEINKLE's cell: the smaller of span / (density x 1.08) and the side of a square of area / density² x 1.4.
    const double d = std::clamp(density, 1.0, 200.0);
    const double areaStep = std::sqrt(std::max(area, 1e-12) / (d * d)) * 1.4;
    return std::min(span / (d * 1.08), areaStep);
}

// ---- the cloth's own goals (bundled: one goal for every edge or hinge of a piece) ------------------------------------------

// How much a squashed edge counts against a stretched one.
constexpr double kSquash = 0.15;
constexpr double kFabricSquash = 0.6;  // card 68A: with a fabric preset

class StretchGoal : public ph::Goal {
public:
    std::vector<std::pair<int, int>> edges;
    std::vector<double> rest;
    std::vector<int> degree;  // edges at each point
    std::vector<double> stiff;  // card 68A: each edge's fabric stiffness (empty: 1)
    double squash = kSquash;    // card 68A: a fabric resists squashing more (it buckles into folds rather than shrinking)
    std::shared_ptr<const ClothScale> scale;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        const double s = scale ? scale->now.load(std::memory_order_relaxed) : 1.0;
        for (size_t e = 0; e < edges.size(); ++e) {
            const auto [a, b] = edges[e];
            const ON_3dVector d = p[b] - p[a];
            const double len = d.Length();
            if (len < 1e-12) continue;
            // Cloth wrinkles rather than pushes back: a squashed edge counts for little (Inflate's way).
            const double want = rest[e] * s;
            const double k = (len < want ? squash : 1.0) * (stiff.empty() ? 1.0 : stiff[e]);
            const ON_3dVector c = d * ((len - want) / (2 * len));
            m[a] += c * k, m[b] -= c * k;
            w[a] += k, w[b] += k;
        }
        // Each point: the mean of its edges' moves, with one weight per point (not one per edge): every point of the cloth
        // then weighs the same, so a load moves the edge of a sheet as it moves its middle (one goal per edge would let the
        // edge, with fewer springs, fall faster and the sheet crumple as it falls). Squashed edges lower it.
        for (size_t i = 0; i < n; ++i)
            if (w[i] > 0) m[i] = m[i] / w[i], w[i] = strength * w[i] / std::max(1, degree[i]);
    }
    double residual(const ON_3dPoint* p) const override
    {
        const double s = scale ? scale->now.load(std::memory_order_relaxed) : 1.0;
        double worst = 0;
        for (size_t e = 0; e < edges.size(); ++e) worst = std::max(worst, std::fabs(p[edges[e].first].DistanceTo(p[edges[e].second]) - rest[e] * s));
        return worst;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        for (const auto& [a, b] : edges) lines.emplace_back(p[a], p[b]);
    }
};

// Bending across every inner edge, as a hinge flat at rest: the two tips of the edge's triangles kept at their flat
// distance (the length goal's projection, between the tips). A first version turned the tips about the edge (the 72D
// hinge's projection, by the fold's angle): with the stretch and the momentum it never settled (a sheet hung from two
// corners still swung after 40,000 iterations); the tips' distance settles (rest after 27,000) and gives the same
// resistance near flat, weaker as the fold gets sharp (cloth folds rather than bends).
class BendGoal : public ph::Goal {
public:
    std::vector<std::array<int, 4>> hinges;  // a, b (the shared edge), c, d (the tips)
    std::vector<double> rest;                // the tips' flat distance
    std::shared_ptr<const ClothScale> scale;
    // Card 68A: a fabric's bending, linear in the fold: per hinge the four points' weights K (from the flat triangles'
    // cotangents, the discrete quadratic bending of the public papers on inextensible surfaces), the hinge wanting
    // sum K_i x_i = 0 (true of any flat four), projected: x_i moved by -K_i C / sum K_j^2. Unlike the tips' distance (which
    // resists a fold only by its square), it resists a gentle curve as firmly as a sharp one, so a stiff fabric keeps
    // large, few folds.
    std::vector<std::array<double, 4>> K;
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        if (!K.empty()) {
            for (size_t k = 0; k < hinges.size(); ++k) {
                const auto& h = hinges[k];
                const auto& kk = K[k];
                ON_3dVector C = ON_3dVector::ZeroVector;
                double s2 = 0;
                for (int j = 0; j < 4; ++j) C += ON_3dVector(p[h[size_t(j)]]) * kk[size_t(j)], s2 += kk[size_t(j)] * kk[size_t(j)];
                if (!(s2 > 1e-24)) continue;
                for (int j = 0; j < 4; ++j) m[h[size_t(j)]] -= C * (kk[size_t(j)] / s2), w[h[size_t(j)]] += 1;
            }
            for (size_t i = 0; i < n; ++i)
                if (w[i] > 0) m[i] = m[i] / w[i], w[i] = strength;
            return;
        }
        const double s = scale ? scale->now.load(std::memory_order_relaxed) : 1.0;
        for (size_t k = 0; k < hinges.size(); ++k) {
            const int c = hinges[k][2], d = hinges[k][3];
            const ON_3dVector v = p[d] - p[c];
            const double len = v.Length();
            if (len < 1e-12) continue;
            const ON_3dVector mv = v * ((len - rest[k] * s) / (2 * len));
            m[c] += mv, m[d] -= mv;
            w[c] += 1, w[d] += 1;
        }
        for (size_t i = 0; i < n; ++i)
            if (w[i] > 0) m[i] = m[i] / w[i], w[i] = strength;  // one weight per point, as the stretch
    }
    // The largest fold, radians (0: flat).
    double residual(const ON_3dPoint* p) const override
    {
        double worst = 0;
        ON_3dPoint q[4];
        for (const auto& h : hinges) {
            for (int k = 0; k < 4; ++k) q[k] = p[h[size_t(k)]];
            worst = std::max(worst, std::fabs(ph::dihedral(q)));
        }
        return worst;
    }
};

class SeamGoal : public ph::Goal {
public:
    double most = 0;  // the largest move a pair is given in one iteration (0: any)
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        for (size_t i = 0; i + 1 < start.size(); i += 2) {
            ON_3dVector d = (p[i + 1] - p[i]) * 0.5;
            const double len = d.Length();
            if (most > 0 && len > most) d = d * (most / len);
            m[i] = d, m[i + 1] = -d;
            w[i] = w[i + 1] = strength;
        }
    }
    double residual(const ON_3dPoint* p) const override
    {
        double worst = 0;
        for (size_t i = 0; i + 1 < start.size(); i += 2) worst = std::max(worst, p[i].DistanceTo(p[i + 1]));
        return worst;
    }
    void show(const ON_3dPoint* p, std::vector<ON_Line>& lines, std::vector<ON_3dPoint>&) const override
    {
        for (size_t i = 0; i + 1 < start.size(); i += 2) lines.emplace_back(p[i], p[i + 1]);
    }
};

// Card 68A: cloth kept a thickness off itself and other cloth. Every point goes into a hash of cells a little more than
// a thickness wide; a point looks in its cell and the 26 round it for points nearer than the thickness that are not its
// neighbours on the cloth (within two links, a seam's two sides as one), and the two are pushed apart, half each, to the
// thickness. Hard (applied after the average, as the bodies are): in the average a seam or the load would win and a fold
// pass through. A point pushed by several pairs gets the mean of its pushes.
class SelfCollideGoal : public ph::Goal {
public:
    double thickness = 1;
    std::vector<int> node;                 // per point: its node (a seam's sides joined)
    std::vector<std::vector<int>> nearby;  // per node: the nodes within two links, sorted
    mutable std::vector<int> head, next, count;
    mutable std::vector<std::int64_t> slotKey;
    mutable std::vector<std::array<std::int64_t, 3>> cellOf;
    bool neighbours(int i, int j) const
    {
        const int a = node[size_t(i)], b = node[size_t(j)];
        if (a == b) return true;
        const auto& v = nearby[size_t(a)];
        return std::binary_search(v.begin(), v.end(), b);
    }
    static std::int64_t cellKey(std::int64_t x, std::int64_t y, std::int64_t z)
    {
        return ((x & 0x1FFFFF) << 42) | ((y & 0x1FFFFF) << 21) | (z & 0x1FFFFF);
    }
    // The pairs that may touch: those nearer than the thickness and a skin (half the thickness), found with the hash and
    // kept until some point has moved more than half the skin since (a Verlet list: the hash is built now and then, not
    // twice an iteration).
    mutable std::vector<std::pair<int, int>> cand;
    mutable std::vector<ON_3dPoint> builtAt;
    void candidates(const ON_3dPoint* p) const
    {
        const size_t n = start.size();
        const double skin = 0.5 * thickness;
        if (builtAt.size() == n) {
            double most = 0;
            for (size_t i = 0; i < n; ++i) most = std::max(most, (p[i] - builtAt[i]).LengthSquared());
            if (most < 0.25 * skin * skin) return;
        }
        cand.clear();
        builtAt.assign(p, p + n);
        const double reach = thickness + skin, inv = 1.0 / reach;
        size_t cap = 1;
        while (cap < 2 * n) cap <<= 1;
        head.assign(cap, -1), slotKey.assign(cap, 0), next.assign(n, -1), cellOf.resize(n);
        auto find = [&](std::int64_t key) -> size_t {
            size_t h = size_t((std::uint64_t(key) * 0x9E3779B97F4A7C15ull) >> 24) & (cap - 1);
            while (head[h] >= 0 && slotKey[h] != key) h = (h + 1) & (cap - 1);
            return h;
        };
        for (size_t i = 0; i < n; ++i) {
            cellOf[i] = {std::int64_t(std::floor(p[i].x * inv)), std::int64_t(std::floor(p[i].y * inv)), std::int64_t(std::floor(p[i].z * inv))};
            const std::int64_t key = cellKey(cellOf[i][0], cellOf[i][1], cellOf[i][2]);
            const size_t h = find(key);
            slotKey[h] = key;
            next[i] = head[h];
            head[h] = int(i);
        }
        const double r2 = reach * reach;
        for (size_t i = 0; i < n; ++i)
            for (int dx = -1; dx <= 1; ++dx)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dz = -1; dz <= 1; ++dz) {
                        const size_t h = find(cellKey(cellOf[i][0] + dx, cellOf[i][1] + dy, cellOf[i][2] + dz));
                        for (int j = head[h]; j >= 0; j = next[size_t(j)]) {
                            if (size_t(j) <= i) continue;
                            if ((p[j] - p[i]).LengthSquared() >= r2 || neighbours(int(i), j)) continue;
                            cand.push_back({int(i), j});
                        }
                    }
    }
    // Calls f(i, j, d, v) for every pair nearer than the thickness that are not neighbours (v from i to j, d its length).
    template <class F>
    void pairs(const ON_3dPoint* p, F&& f) const
    {
        if (start.size() < 2) return;
        candidates(p);
        const double t2 = thickness * thickness;
        for (const auto& [i, j] : cand) {
            const ON_3dVector d = p[j] - p[i];
            const double d2 = d * d;
            if (d2 >= t2 || d2 < 1e-24) continue;
            f(i, j, std::sqrt(d2), d);
        }
    }
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        count.assign(n, 0);
        pairs(p, [&](int i, int j, double d, const ON_3dVector& v) {
            const ON_3dVector push = v * ((thickness - d) / (2 * d));
            m[size_t(i)] -= push, m[size_t(j)] += push;
            ++count[size_t(i)], ++count[size_t(j)];
        });
        for (size_t i = 0; i < n; ++i)
            if (count[i] > 0) m[i] = m[i] / double(count[i]), w[i] = 1;
    }
    // How far the nearest pair is inside the thickness.
    double residual(const ON_3dPoint* p) const override
    {
        double worst = 0;
        pairs(p, [&](int, int, double d, const ON_3dVector&) { worst = std::max(worst, thickness - d); });
        return worst;
    }
    int contacts(const ON_3dPoint* p, double within) const
    {
        int k = 0;
        pairs(p, [&](int, int, double d, const ON_3dVector&) { k += d < within; });
        return k;
    }
};

// ---- bodies ----------------------------------------------------------------------------------------------------------------

// A triangle mesh with a grid of its triangles: the nearest triangle within `band` of a point, inside by the nearest
// faces' normals (a closed mesh whose faces face out; an open one is one-sided, its faces' front the outside).
class GridMeshBody : public ph::Body {
public:
    std::vector<std::array<ON_3dPoint, 3>> tris;
    std::vector<ON_3dVector> normals;
    ON_BoundingBox bbox;
    double cell = 1, band = 1;
    int nx = 1, ny = 1, nz = 1;
    std::vector<std::vector<int>> cells;
    bool closed = false;  // card 68A: every edge between two faces: a point far inside is told from one outside
    std::vector<unsigned short> steps;   // card 68A: each cell's steps (6-neighbour) to the nearest cell with triangles
    void measureSteps()
    {
        steps.assign(cells.size(), 65535);
        std::vector<size_t> ring, nextRing;
        for (size_t i = 0; i < cells.size(); ++i)
            if (!cells[i].empty()) steps[i] = 0, ring.push_back(i);
        for (unsigned short d = 1; !ring.empty() && d < 64; ++d) {
            nextRing.clear();
            for (size_t c : ring) {
                const int x = int(c % size_t(nx)), y = int((c / size_t(nx)) % size_t(ny)), z = int(c / (size_t(nx) * size_t(ny)));
                const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
                for (const auto& q : nb) {
                    if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= nx || q[1] >= ny || q[2] >= nz) continue;
                    const size_t k = at(q[0], q[1], q[2]);
                    if (steps[k] > d) steps[k] = d, nextRing.push_back(k);
                }
            }
            ring.swap(nextRing);
        }
    }
    mutable std::vector<unsigned> stamp;  // card 68A: the triangles tried in this query
    mutable unsigned tick = 0;
    // Card 68A: inside a closed mesh by the crossings of a ray along +x (counted in the grid's cells along it, each crossing
    // once: in the cell its x lies in).
    // Card 68A: each cell of a closed mesh's grid: 1 holds triangles, 2 outside (reached from the grid's rim through empty
    // cells), 0 inside.
    std::vector<char> side;
    void fill()
    {
        side.assign(cells.size(), 0);
        for (size_t i = 0; i < cells.size(); ++i)
            if (!cells[i].empty()) side[i] = 1;
        std::vector<size_t> todo;
        for (int x = 0; x < nx; ++x)
            for (int y = 0; y < ny; ++y)
                for (int z = 0; z < nz; ++z)
                    if ((x == 0 || y == 0 || z == 0 || x == nx - 1 || y == ny - 1 || z == nz - 1) && side[at(x, y, z)] == 0)
                        side[at(x, y, z)] = 2, todo.push_back(at(x, y, z));
        while (!todo.empty()) {
            const size_t c = todo.back();
            todo.pop_back();
            const int x = int(c % size_t(nx)), y = int((c / size_t(nx)) % size_t(ny)), z = int(c / (size_t(nx) * size_t(ny)));
            const int nb[6][3] = {{x - 1, y, z}, {x + 1, y, z}, {x, y - 1, z}, {x, y + 1, z}, {x, y, z - 1}, {x, y, z + 1}};
            for (const auto& q : nb) {
                if (q[0] < 0 || q[1] < 0 || q[2] < 0 || q[0] >= nx || q[1] >= ny || q[2] >= nz) continue;
                const size_t k = at(q[0], q[1], q[2]);
                if (side[k] == 0) side[k] = 2, todo.push_back(k);
            }
        }
    }
    bool insideFar(const ON_3dPoint& p) const
    {
        if (!closed || !bbox.IsPointIn(p)) return false;
        int c[3];
        index(p, c);
        if (side.size() == cells.size() && side[at(c[0], c[1], c[2])] != 1) return side[at(c[0], c[1], c[2])] == 0;
        int crossings = 0;
        for (int x = c[0]; x < nx; ++x) {
            const double x0 = bbox.m_min.x + x * cell, x1 = x0 + cell;
            for (int i : cells[at(x, c[1], c[2])]) {
                const auto& t = tris[size_t(i)];
                // The ray p + s (1, 0, 0), s > 0, against the triangle (Moller-Trumbore with the direction x).
                const ON_3dVector e1 = t[1] - t[0], e2 = t[2] - t[0];
                const ON_3dVector h(0, -e2.z, e2.y);  // (1,0,0) x e2
                const double a = e1 * h;
                if (std::fabs(a) < 1e-14) continue;
                const ON_3dVector sv = p - t[0];
                const double u = (sv * h) / a;
                if (u < 0 || u > 1) continue;
                const ON_3dVector q = ON_CrossProduct(sv, e1);
                const double v = q.x / a;  // (1,0,0) . q
                if (v < 0 || u + v > 1) continue;
                const double sd = (e2 * q) / a;
                if (sd <= 0) continue;
                const double hx = p.x + sd;
                if (hx < x0 || (hx >= x1 && x < nx - 1)) continue;  // counted in the cell it lies in
                ++crossings;
            }
        }
        return crossings % 2 == 1;
    }
    double nearestAll(const ON_3dPoint& p, ON_3dPoint& closest, int& which) const
    {

        double best = ON_DBL_MAX;
        which = -1;
        for (size_t i = 0; i < tris.size(); ++i) {
            const ON_3dPoint c = ph::closestOnTriangle(p, tris[i][0], tris[i][1], tris[i][2]);
            const double d2 = (c - p) * (c - p);
            if (d2 < best) best = d2, which = int(i), closest = c;
        }
        return std::sqrt(best);
    }
    void build()
    {
        for (const auto& t : tris) {
            ON_3dVector n = ON_CrossProduct(t[1] - t[0], t[2] - t[0]);
            n.Unitize();
            normals.push_back(n);
            for (const auto& p : t) bbox.Set(p, bbox.IsValid());
        }
        const ON_3dVector size = bbox.Diagonal();
        // About 48 cells along the longest side, no smaller than half the band. Card 68A: finer for a fine mesh (a SubD body's
        // tens of thousands of triangles): a few triangles a cell, at most two million cells.
        cell = std::max({size.x, size.y, size.z, 1e-9}) / 48;
        if (tris.size() > 4000) {
            const double area = std::max(2 * (size.x * size.y + size.y * size.z + size.z * size.x), 1e-18);
            cell = std::min(cell, std::sqrt(area * 2 / double(tris.size())));
        }
        cell = std::max(cell, band * 0.5);
        cell = std::max(cell, std::cbrt(std::max(size.x * size.y * size.z, 1e-27) / 2e6));
        nx = std::max(1, int(std::ceil(size.x / cell)) + 1), ny = std::max(1, int(std::ceil(size.y / cell)) + 1),
        nz = std::max(1, int(std::ceil(size.z / cell)) + 1);
        cells.assign(size_t(nx) * size_t(ny) * size_t(nz), {});
        for (size_t i = 0; i < tris.size(); ++i) {
            ON_BoundingBox b;
            for (const auto& p : tris[i]) b.Set(p, b.IsValid());
            int lo[3], hi[3];
            index(b.m_min, lo), index(b.m_max, hi);
            for (int x = lo[0]; x <= hi[0]; ++x)
                for (int y = lo[1]; y <= hi[1]; ++y)
                    for (int z = lo[2]; z <= hi[2]; ++z) cells[at(x, y, z)].push_back(int(i));
        }
    }
    void index(const ON_3dPoint& p, int* c) const
    {
        c[0] = std::clamp(int(std::floor((p.x - bbox.m_min.x) / cell)), 0, nx - 1);
        c[1] = std::clamp(int(std::floor((p.y - bbox.m_min.y) / cell)), 0, ny - 1);
        c[2] = std::clamp(int(std::floor((p.z - bbox.m_min.z) / cell)), 0, nz - 1);
    }
    size_t at(int x, int y, int z) const { return (size_t(z) * size_t(ny) + size_t(y)) * size_t(nx) + size_t(x); }
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        // Out of reach: far outside (no push).
        const ON_3dVector grow(band, band, band);
        if (p.x < bbox.m_min.x - band || p.y < bbox.m_min.y - band || p.z < bbox.m_min.z - band || p.x > bbox.m_max.x + band ||
            p.y > bbox.m_max.y + band || p.z > bbox.m_max.z + band) {
            closest = p, normal = ON_3dVector::ZAxis;
            return 1e300;
        }
        // Card 68A: a point in the grid whose cell is more than the band from every cell with triangles: far outside, or
        // (a closed part) inside.
        if (!steps.empty() && bbox.IsPointIn(p)) {
            int c[3];
            index(p, c);
            const unsigned short k = steps[at(c[0], c[1], c[2])];
            if (k >= 2 && (k - 1) * cell > band) {
                if (insideFar(p)) {
                    int which = -1;
                    const double d = nearestAll(p, closest, which);
                    normal = which >= 0 ? normals[size_t(which)] : ON_3dVector::ZAxis;
                    return -d;
                }
                closest = p, normal = ON_3dVector::ZAxis;
                return 1e300;
            }
        }
        int lo[3], hi[3];
        index(p - grow, lo), index(p + grow, hi);
        double best = band * band * 1.0000001;
        int bi = -1;
        ON_3dPoint bc;
        // Card 68A: shells of cells round the point's own, nearest first, each triangle tried once (a stamp per triangle),
        // stopping once the nearest found is nearer than the next shell can be; the triangles tried kept for the side below.
        // (The stamps are the body's own: a body is asked from one thread at a time, the solver's.)
        thread_local std::vector<std::pair<int, ON_3dPoint>> tried;
        if (stamp.size() != tris.size()) stamp.assign(tris.size(), 0), tick = 0;
        if (++tick == 0) std::fill(stamp.begin(), stamp.end(), 0u), tick = 1;
        tried.clear();
        int c0[3];
        index(p, c0);
        const int shells = std::max({c0[0] - lo[0], hi[0] - c0[0], c0[1] - lo[1], hi[1] - c0[1], c0[2] - lo[2], hi[2] - c0[2]});
        for (int r = 0; r <= shells; ++r) {
            for (int x = std::max(lo[0], c0[0] - r); x <= std::min(hi[0], c0[0] + r); ++x)
                for (int y = std::max(lo[1], c0[1] - r); y <= std::min(hi[1], c0[1] + r); ++y)
                    for (int z = std::max(lo[2], c0[2] - r); z <= std::min(hi[2], c0[2] + r); ++z) {
                        if (std::max({std::abs(x - c0[0]), std::abs(y - c0[1]), std::abs(z - c0[2])}) != r) continue;  // this shell only
                        for (int i : cells[at(x, y, z)]) {
                            if (stamp[size_t(i)] == tick) continue;
                            stamp[size_t(i)] = tick;
                            const auto& t = tris[size_t(i)];
                            const ON_3dPoint c = ph::closestOnTriangle(p, t[0], t[1], t[2]);
                            tried.push_back({i, c});
                            const double d2 = (c - p) * (c - p);
                            if (d2 < best) best = d2, bi = i, bc = c;
                        }
                    }
            // Anything in a farther shell is at least r cells away.
            if (bi >= 0 && std::sqrt(best) <= r * cell) break;
        }
        if (bi < 0) {
            // Card 68A: deep inside a closed part (cloth started inside it): pushed out to its nearest face.
            if (insideFar(p)) {
                int which = -1;
                const double d = nearestAll(p, closest, which);
                normal = which >= 0 ? normals[size_t(which)] : ON_3dVector::ZAxis;
                return -d;
            }
            closest = p, normal = ON_3dVector::ZAxis;
            return 1e300;
        }
        // The side: the mean normal of the faces as near as the nearest (an edge or a corner is shared by several).
        ON_3dVector ns = ON_3dVector::ZeroVector;
        for (const auto& [i, c] : tried)
            if (c.DistanceTo(bc) <= 1e-9 * cell + 1e-12) ns += normals[size_t(i)];
        if (!ns.Unitize()) ns = normals[size_t(bi)];
        const double d = std::sqrt(best);
        const bool inside = (p - bc) * ns < 0;
        closest = bc;
        if (d > 1e-12) normal = (p - bc) / d * (inside ? -1.0 : 1.0);
        else normal = ns;
        return inside ? -d : d;
    }
    ON_BoundingBox box() const override { return bbox; }
};

// Card 68A: several bodies as one, inside any of them is inside (the union's signed distance: the least).
class UnionBody : public ph::Body {
public:
    std::vector<ph::BodyPtr> parts;
    ON_BoundingBox bbox;
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        double best = 1e300;
        closest = p, normal = ON_3dVector::ZAxis;
        for (const ph::BodyPtr& b : parts) {
            ON_3dPoint c;
            ON_3dVector n;
            const double d = b->distance(p, c, n);
            if (d < best) best = d, closest = c, normal = n;
        }
        return best;
    }
    ON_BoundingBox box() const override { return bbox; }
};

// Card 68A: the half-space below a plane (the floor's friction).
class FloorBody : public ph::Body {
public:
    ON_Plane plane;
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        const double d = (p - plane.origin) * plane.zaxis;
        closest = p - plane.zaxis * d, normal = plane.zaxis;
        return d;
    }
    ON_BoundingBox box() const override { return ON_BoundingBox(ON_3dPoint(-1e12, -1e12, -1e12), ON_3dPoint(1e12, 1e12, 1e12)); }
};

// Friction against a body: a point touching it (within 1.5 gaps of its surface) is pulled back, along the surface only,
// to where it was when ClothSim last looked (every few iterations): sliding is held back, the push off the body is the
// collision's. A push that is never "met" (`force`): left out of the energy and the residuals.
class FrictionGoal : public ph::Goal {
public:
    ph::BodyPtr body;
    double margin = 0;
    ON_BoundingBox reach;
    std::shared_ptr<const ClothFriction> state;
    std::vector<double> scale;  // card 68A: per point, its fabric's friction (empty: 1)
    void project(const ON_3dPoint* p, ON_3dVector* m, double* w) const override
    {
        const size_t n = start.size();
        for (size_t i = 0; i < n; ++i) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        if (!state || state->anchor.size() != n) return;
        for (size_t i = 0; i < n; ++i) {
            if (!reach.IsPointIn(p[i])) continue;
            ON_3dPoint c;
            ON_3dVector nn;
            if (body->distance(p[i], c, nn) > 1.5 * margin + 1e-9) continue;
            ON_3dVector v = state->anchor[i] - p[i];
            v = v - nn * (v * nn);
            m[i] = v, w[i] = strength * (scale.empty() ? 1.0 : scale[i]);
            if (!(w[i] > 0)) m[i] = ON_3dVector::ZeroVector, w[i] = 0;
        }
    }
};

class SdfBody : public ph::Body {
public:
    SdfTree tree;
    ON_Xform toTree, toWorld;
    double scale = 1;  // world lengths per tree length
    ON_BoundingBox bbox;
    double eps = 1e-3;
    double field(const ON_3dPoint& p) const
    {
        ON_3dPoint q = p;
        q.Transform(toTree);
        return sdfDistance(tree, q) * scale;
    }
    double distance(const ON_3dPoint& p, ON_3dPoint& closest, ON_3dVector& normal) const override
    {
        const double d = field(p);
        ON_3dVector g(field(p + ON_3dVector(eps, 0, 0)) - field(p - ON_3dVector(eps, 0, 0)), field(p + ON_3dVector(0, eps, 0)) - field(p - ON_3dVector(0, eps, 0)),
                      field(p + ON_3dVector(0, 0, eps)) - field(p - ON_3dVector(0, 0, eps)));
        if (!g.Unitize()) g = ON_3dVector::ZAxis;
        normal = g;
        closest = p - g * d;
        return d;
    }
    ON_BoundingBox box() const override { return bbox; }
};

bool brepIsSphere(const ON_Brep& b, double tol, ON_Sphere& s)
{
    return b.m_F.Count() == 1 && b.m_F[0].SurfaceOf() && b.m_F[0].SurfaceOf()->IsSphere(&s, std::max(tol, 1e-9));
}

// Six planar faces, eight vertices at the corners of its box in the object's frame (or the world's).
bool brepIsBox(const ON_Brep& b, const ON_Plane& frame, double tol, ON_Plane& f, ON_Interval* iv)
{
    if (b.m_F.Count() != 6 || b.m_V.Count() != 8) return false;
    for (int i = 0; i < 6; ++i)
        if (!b.m_F[i].SurfaceOf() || !b.m_F[i].SurfaceOf()->IsPlanar(nullptr, std::max(tol, 1e-9))) return false;
    for (const ON_Plane& pl : {frame, ON_Plane::World_xy}) {
        ON_BoundingBox box;
        auto local = [&](const ON_3dPoint& p) {
            const ON_3dVector d = p - pl.origin;
            return ON_3dPoint(d * pl.xaxis, d * pl.yaxis, d * pl.zaxis);
        };
        for (int i = 0; i < 8; ++i) box.Set(local(b.m_V[i].point), box.IsValid());
        bool corners = true;
        for (int i = 0; i < 8 && corners; ++i) {
            const ON_3dPoint l = local(b.m_V[i].point);
            for (int k = 0; k < 3; ++k)
                if (std::min(std::fabs(l[k] - box.m_min[k]), std::fabs(l[k] - box.m_max[k])) > std::max(tol, 1e-9) * 10) corners = false;
        }
        if (!corners) continue;
        f = pl;
        for (int k = 0; k < 3; ++k) iv[k] = ON_Interval(box.m_min[k], box.m_max[k]);
        return true;
    }
    return false;
}

// A cylindrical side and two flat caps.
bool brepIsCylinder(const ON_Brep& b, double tol, ON_3dPoint& base, ON_3dVector& axis, double& r)
{
    if (b.m_F.Count() != 3) return false;
    int side = -1, flat = 0;
    ON_Cylinder cyl;
    for (int i = 0; i < 3; ++i) {
        const ON_Surface* s = b.m_F[i].SurfaceOf();
        if (!s) return false;
        if (s->IsPlanar(nullptr, std::max(tol, 1e-9))) ++flat;
        else if (s->IsCylinder(&cyl, std::max(tol, 1e-9))) side = i;
    }
    if (side < 0 || flat != 2) return false;
    ON_3dVector z = cyl.circle.plane.zaxis;
    z.Unitize();
    double lo = ON_DBL_MAX, hi = -ON_DBL_MAX;
    for (int i = 0; i < b.m_V.Count(); ++i) {
        const double t = (b.m_V[i].point - cyl.circle.plane.origin) * z;
        lo = std::min(lo, t), hi = std::max(hi, t);
    }
    if (!(hi > lo)) {
        const ON_BoundingBox bb = b.BoundingBox();
        for (int i = 0; i < 8; ++i) {
            const double t = (bb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1) - cyl.circle.plane.origin) * z;
            lo = std::min(lo, t), hi = std::max(hi, t);
        }
    }
    base = cyl.circle.plane.origin + z * lo;
    axis = z * (hi - lo);
    r = cyl.circle.radius;
    return hi > lo && r > 0;
}

}  // namespace

// ---- meshing -------------------------------------------------------------------------------------------------------------------

const ClothPieceMesh::Segment* ClothPieceMesh::segment(int id) const
{
    for (const Segment& s : segments)
        if (s.id == id) return &s;
    return nullptr;
}

ON_Mesh ClothPieceMesh::mesh(const std::vector<ON_3dPoint>& points) const
{
    ON_Mesh m(int(triangles.size()), int(points.size()), true, false);
    for (const ON_3dPoint& p : points) m.m_V.Append(ON_3fPoint(p));
    // Exact places too (the Solver node finds its particles by them).
    m.UpdateDoublePrecisionVertices();
    for (size_t i = 0; i < points.size() && int(i) < m.m_dV.Count(); ++i) m.m_dV[int(i)] = points[i];
    for (const auto& t : triangles) m.SetTriangle(m.m_F.Count(), t[0], t[1], t[2]);
    m.ComputeFaceNormals();
    m.ComputeVertexNormals();
    return m;
}

double clothCellSize(const Document& doc, double density)
{
    double best = 0, bestArea = -1;
    for (const Object* o : pieceObjects(doc)) {
        const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
        if (!c) continue;
        const ON_Plane pl = flatPlane(*c, o->frame);
        std::vector<ON_2dPoint> l;
        ON_BoundingBox box;
        const ON_Interval d = c->Domain();
        for (int i = 0; i < 256; ++i) {
            double u = 0, v = 0;
            pl.ClosestPointTo(c->PointAt(d.ParameterAt(i / 256.0)), &u, &v);
            l.emplace_back(u, v);
            box.Set(ON_3dPoint(u, v, 0), box.IsValid());
        }
        const double area = std::fabs(polygonArea(l));
        // The largest cloth piece decides (a rigid frame only when there is no cloth).
        const double rank = area * (o->pattern->rigid ? 1e-6 : 1);
        if (rank > bestArea) {
            bestArea = rank;
            best = weinkleStep(std::max(box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y), area, density);
        }
    }
    return best;
}

bool meshOutline(const std::vector<ON_3dPoint>& outline, const ON_Plane& plane, double cell, std::vector<ON_3dPoint>& points,
                 std::vector<std::array<int, 3>>& triangles, std::string* why)
{
    Outline2D o;
    std::vector<ON_2dPoint> poly;
    for (const ON_3dPoint& p : outline) {
        double u = 0, v = 0;
        plane.ClosestPointTo(p, &u, &v);
        poly.emplace_back(u, v);
    }
    if (poly.size() > 2 && poly.front().DistanceTo(poly.back()) < 1e-12) poly.pop_back();
    if (poly.size() < 3 || !(cell > 0)) {
        if (why) *why = "the outline has no area";
        return false;
    }
    // Resampled about a cell apart.
    double L = 0;
    for (size_t i = 0; i < poly.size(); ++i) L += poly[i].DistanceTo(poly[(i + 1) % poly.size()]);
    const int n = std::max(3, int(std::lround(L / cell)));
    size_t seg = 0;
    double acc = 0;
    for (int k = 0; k < n; ++k) {
        const double s = L * k / n;
        while (seg + 1 < poly.size() && acc + poly[seg].DistanceTo(poly[seg + 1]) < s) acc += poly[seg].DistanceTo(poly[seg + 1]), ++seg;
        const ON_2dPoint &a = poly[seg], &b = poly[(seg + 1) % poly.size()];
        const double l = a.DistanceTo(b);
        const double t = l > 0 ? std::clamp((s - acc) / l, 0.0, 1.0) : 0;
        o.pts.push_back(a + t * (b - a));
        o.owner.push_back(0);
        o.fraction.push_back(double(k) / n);
    }
    std::vector<ON_2dPoint> out;
    if (!triangulate(o, cell, out, triangles, why)) return false;
    points.clear();
    for (const ON_2dPoint& p : out) points.push_back(plane.PointAt(p.x, p.y));
    // Points no triangle uses dropped.
    std::vector<int> remap(points.size(), -1);
    std::vector<ON_3dPoint> kept;
    for (auto& t : triangles)
        for (int& v : t) {
            if (remap[size_t(v)] < 0) remap[size_t(v)] = int(kept.size()), kept.push_back(points[size_t(v)]);
            v = remap[size_t(v)];
        }
    points = std::move(kept);
    return true;
}

ClothMeshing meshPattern(const Document& doc, double cell)
{
    ClothMeshing out;
    const ClothParams params = clothParams(doc);
    if (!(cell > 0)) cell = clothCellSize(doc, params.meshDensity);
    out.cell = cell;
    if (!(cell > 0)) return out;
    // Each piece: its curve measured.
    struct Src {
        const Object* o = nullptr;
        const ON_Curve* c = nullptr;
        double L = 0;
        std::map<int, std::vector<double>> fr;  // a segment's point fractions (0 .. <1), once given
    };
    std::vector<Src> src;
    std::map<std::string, size_t> byUuid;
    for (const Object* o : pieceObjects(doc)) {
        const ON_Curve* c = ON_Curve::Cast(o->geometry.get());
        if (!c || o->pattern->segments.empty()) continue;
        Src s;
        s.o = o, s.c = c;
        const ON_Interval d = c->Domain();
        s.L = arcLength(*c, d.Min(), d.Max());
        if (!(s.L > 0)) continue;
        char u[37];
        byUuid[ON_UuidToString(o->uuid, u)] = src.size();
        src.push_back(std::move(s));
    }
    auto find = [&](const SeamSide& side, size_t& piece, const PatternSegment*& seg) {
        char u[37];
        const auto it = byUuid.find(ON_UuidToString(side.piece, u));
        if (it == byUuid.end()) return false;
        piece = it->second;
        seg = segmentOf(*src[piece].o->pattern, side.segment);
        return seg != nullptr;
    };
    auto uniqueSorted = [](std::vector<double>& v) {
        std::sort(v.begin(), v.end());
        std::vector<double> u;
        for (double x : v)
            if (u.empty() || x - u.back() > 1e-9) u.push_back(x);
        v = std::move(u);
    };
    // Seams first: both sides get the same points at the same fractions (a chain's junctions on both sides).
    for (const SeamAt& at : allSeams(doc)) {
        const PatternSeam& sm = *at.seam;
        size_t pa = 0;
        const PatternSegment* sa = nullptr;
        if (!find(sm.a, pa, sa) || sm.b.empty()) {
            out.problems.push_back("seam " + sm.name + " is broken (a side is gone): not sewn");
            continue;
        }
        std::vector<std::pair<size_t, const PatternSegment*>> bs;
        double LB = 0;
        bool ok = true;
        for (const SeamSide& s : sm.b) {
            size_t pb = 0;
            const PatternSegment* sb = nullptr;
            if (!find(s, pb, sb)) ok = false;
            else bs.push_back({pb, sb}), LB += sb->length * src[pb].L;
        }
        if (!ok || !(LB > 0)) {
            out.problems.push_back("seam " + sm.name + " is broken (a side is gone): not sewn");
            continue;
        }
        const double LA = sa->length * src[pa].L;
        std::vector<double> junction = {0};
        for (const auto& [pb, sb] : bs) junction.push_back(junction.back() + sb->length * src[pb].L / LB);
        junction.back() = 1;
        // The chain's fractions: those any side has already (mapped), the junctions, else even steps.
        std::vector<double> S = junction;
        bool any = false;
        if (auto it = src[pa].fr.find(sa->id); it != src[pa].fr.end()) {
            any = true;
            for (double f : it->second) S.push_back(sm.reversed ? 1 - f : f);
        }
        for (size_t j = 0; j < bs.size(); ++j)
            if (auto it = src[bs[j].first].fr.find(bs[j].second->id); it != src[bs[j].first].fr.end()) {
                any = true;
                for (double f : it->second) S.push_back(junction[j] + f * (junction[j + 1] - junction[j]));
            }
        if (!any) {
            const int N = std::max(1, int(std::lround(std::max(LA, LB) / cell)));
            for (int i = 0; i <= N; ++i) S.push_back(double(i) / N);
        }
        uniqueSorted(S);
        if (!src[pa].fr.count(sa->id)) {
            std::vector<double> fa;
            for (double s : S) fa.push_back(sm.reversed ? 1 - s : s);
            uniqueSorted(fa);
            if (!fa.empty() && fa.back() > 1 - 1e-9) fa.pop_back();
            src[pa].fr[sa->id] = fa;
        }
        for (size_t j = 0; j < bs.size(); ++j) {
            auto& fr = src[bs[j].first].fr;
            if (fr.count(bs[j].second->id)) continue;
            std::vector<double> fb;
            const double w = junction[j + 1] - junction[j];
            for (double s : S)
                if (s >= junction[j] - 1e-12 && s < junction[j + 1] - 1e-9 && w > 0) fb.push_back(std::clamp((s - junction[j]) / w, 0.0, 1.0));
            uniqueSorted(fb);
            fr[bs[j].second->id] = fb;
        }
    }
    // Each piece meshed.
    std::vector<std::map<int, std::vector<double>>> fractionsOf(src.size());
    for (size_t pi = 0; pi < src.size(); ++pi) {
        Src& s = src[pi];
        const PatternPiece& pp = *s.o->pattern;
        ClothPieceMesh pm;
        pm.object = s.o->id, pm.uuid = s.o->uuid, pm.name = pp.name, pm.rigid = pp.rigid, pm.shrink = pp.shrink, pm.force = pp.force,
        pm.color = pp.color;
        pm.fabric = pp.fabric;
        pm.grain = grainDegrees(*s.o) * ON_PI / 180;
        const ON_Plane plane = flatPlane(*s.c, s.o->frame);
        pm.plane = plane;
        // The outline: each segment's points in order along the curve.
        Outline2D o;
        std::vector<double> lengths;
        for (size_t k = 0; k < pp.segments.size(); ++k) {
            const PatternSegment& seg = pp.segments[k];
            auto it = s.fr.find(seg.id);
            if (it == s.fr.end()) {
                const int n = std::max(1, int(std::lround(seg.length * s.L / cell)));
                std::vector<double> f;
                for (int i = 0; i < n; ++i) f.push_back(double(i) / n);
                it = s.fr.emplace(seg.id, f).first;
            }
            for (double f : it->second) {
                double cf = std::fmod(seg.start + seg.length * f, 1.0);
                if (cf < 0) cf += 1;
                lengths.push_back(cf * s.L);
                o.owner.push_back(int(k));
                o.fraction.push_back(f);
            }
        }
        // The points on the curve, by arc length (asked in order, the table made once).
        const ArcLengthTable table = arcLengthTable(*s.c);
        const std::vector<double> ts = parametersAtLengths(*s.c, table, lengths);
        for (size_t i = 0; i < lengths.size(); ++i) {
            const ON_3dPoint p = s.c->PointAt(i < ts.size() ? ts[i] : s.c->Domain().Min());
            double u = 0, v = 0;
            plane.ClosestPointTo(p, &u, &v);
            o.pts.emplace_back(u, v);
        }
        // Points that fall together (a segment shorter than a hair) are one.
        {
            Outline2D d;
            for (size_t i = 0; i < o.pts.size(); ++i) {
                if (!d.pts.empty() && d.pts.back().DistanceTo(o.pts[i]) < 1e-6 * cell) continue;
                d.pts.push_back(o.pts[i]), d.owner.push_back(o.owner[i]), d.fraction.push_back(o.fraction[i]);
            }
            while (d.pts.size() > 1 && d.pts.back().DistanceTo(d.pts.front()) < 1e-6 * cell) d.pts.pop_back(), d.owner.pop_back(), d.fraction.pop_back();
            o = std::move(d);
        }
        std::vector<ON_2dPoint> pts;
        std::string why;
        if (!triangulate(o, cell, pts, pm.triangles, &why)) {
            out.problems.push_back("piece " + pp.name + ": " + why);
            continue;
        }
        // The outline's points stay first and in order; lattice points no triangle uses dropped.
        const int nb = int(o.pts.size());
        std::vector<int> remap(pts.size(), -1);
        for (int i = 0; i < nb; ++i) remap[size_t(i)] = i;
        int next = nb;
        for (auto& t : pm.triangles)
            for (int v : t)
                if (remap[size_t(v)] < 0) remap[size_t(v)] = next++;
        std::vector<ON_2dPoint> kept(static_cast<size_t>(next));
        for (size_t i = 0; i < pts.size(); ++i)
            if (remap[i] >= 0) kept[size_t(remap[i])] = pts[i];
        for (auto& t : pm.triangles)
            for (int& v : t) v = remap[size_t(v)];
        const ON_Xform place = placementXform(doc, *s.o);
        for (const ON_2dPoint& p : kept) {
            const ON_3dPoint f = plane.PointAt(p.x, p.y);
            ON_3dPoint q = f;
            q.Transform(place);
            pm.flat.push_back(f), pm.placed.push_back(q);
        }
        for (int i = 0; i < nb; ++i) pm.outline.push_back(i);
        // Segments: their points in order, and the next segment's first point as the end.
        std::map<int, std::vector<double>> fracs;
        for (size_t k = 0; k < pp.segments.size(); ++k) {
            ClothPieceMesh::Segment sg;
            sg.id = pp.segments[k].id;
            std::vector<double> f;
            for (int i = 0; i < nb; ++i)
                if (o.owner[size_t(i)] == int(k)) sg.points.push_back(i), f.push_back(o.fraction[size_t(i)]);
            if (sg.points.empty()) continue;
            // The end: the point after this segment's last.
            const int last = sg.points.back();
            sg.points.push_back((last + 1) % nb);
            f.push_back(1);
            fracs[sg.id] = f;
            pm.segments.push_back(std::move(sg));
        }
        fractionsOf[pi] = std::move(fracs);
        // Edges.
        std::set<std::uint64_t> seen;
        for (const auto& t : pm.triangles)
            for (int k = 0; k < 3; ++k) {
                const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)];
                if (!seen.insert(edgeKey(a, b)).second) continue;
                pm.edges.push_back({std::min(a, b), std::max(a, b)});
                pm.edgeLength.push_back(pm.flat[size_t(a)].DistanceTo(pm.flat[size_t(b)]));
            }
        out.pieces.push_back(std::move(pm));
    }
    // The seams' pairs: each point on one side with the point at the same fraction on the other (nearest when the two
    // sides' points do not match one to one).
    std::map<std::string, size_t> meshOf;
    for (size_t i = 0; i < out.pieces.size(); ++i) {
        char u[37];
        meshOf[ON_UuidToString(out.pieces[i].uuid, u)] = i;
    }
    std::map<ObjectId, size_t> srcOf;
    for (size_t i = 0; i < src.size(); ++i) srcOf[src[i].o->id] = i;
    for (const SeamAt& at : allSeams(doc)) {
        const PatternSeam& sm = *at.seam;
        struct Pt {
            size_t piece;
            int point;
            double t;
        };
        auto sidePoints = [&](const SeamSide& side, double t0, double t1, std::vector<Pt>& v) {
            char u[37];
            const auto it = meshOf.find(ON_UuidToString(side.piece, u));
            if (it == meshOf.end()) return false;
            const ClothPieceMesh& pm = out.pieces[it->second];
            const ClothPieceMesh::Segment* sg = pm.segment(side.segment);
            if (!sg) return false;
            const size_t si = srcOf[pm.object];
            const auto& f = fractionsOf[si][side.segment];
            for (size_t i = 0; i < sg->points.size(); ++i) v.push_back({it->second, sg->points[i], t0 + f[i] * (t1 - t0)});
            return true;
        };
        std::vector<Pt> A, B;
        bool ok = sidePoints(sm.a, 0, 1, A);
        double LB = 0;
        std::vector<double> lens;
        for (const SeamSide& s : sm.b) {
            const Object* po = pieceByUuid(doc, s.piece);
            const PatternSegment* sg = po ? segmentOf(*po->pattern, s.segment) : nullptr;
            lens.push_back(sg ? segmentLength(*po, *sg) : 0);
            LB += lens.back();
        }
        double acc = 0;
        for (size_t j = 0; ok && j < sm.b.size(); ++j) {
            const double t0 = LB > 0 ? acc / LB : 0;
            acc += lens[j];
            ok = sidePoints(sm.b[j], t0, LB > 0 ? acc / LB : 1, B);
        }
        if (!ok || A.empty() || B.empty()) continue;  // said above (broken), or a piece that could not be meshed
        if (sm.reversed)
            for (Pt& p : A) p.t = 1 - p.t;
        ClothSeamPairs sp;
        sp.name = sm.name;
        sp.strength = sm.strength;
        std::set<std::array<int, 4>> pairs;
        auto nearest = [](const std::vector<Pt>& v, double t, double& d) {
            size_t best = 0;
            d = 1e300;
            for (size_t i = 0; i < v.size(); ++i)
                if (std::fabs(v[i].t - t) < d) d = std::fabs(v[i].t - t), best = i;
            return best;
        };
        for (const Pt& a : A) {
            double d = 0;
            const Pt& b = B[nearest(B, a.t, d)];
            if (d > 1e-7) sp.matched = false;
            pairs.insert({int(a.piece), a.point, int(b.piece), b.point});
        }
        for (const Pt& b : B) {
            double d = 0;
            const Pt& a = A[nearest(A, b.t, d)];
            if (d > 1e-7) sp.matched = false;
            pairs.insert({int(a.piece), a.point, int(b.piece), b.point});
        }
        sp.pairs.assign(pairs.begin(), pairs.end());
        // In order along A.
        std::sort(sp.pairs.begin(), sp.pairs.end(), [&](const auto& x, const auto& y) {
            return x[0] != y[0] ? x[0] < y[0] : x[1] < y[1];
        });
        if (!sp.matched) out.problems.push_back("seam " + sm.name + ": its two sides' points could not all be matched one to one (sewn to the nearest)");
        out.seams.push_back(std::move(sp));
    }
    return out;
}

// ---- bodies ---------------------------------------------------------------------------------------------------------------------

ph::BodyPtr clothMeshBody(const ON_Mesh& m, double band)
{
    // Card 68A: the mesh's points joined by place (a SubD's mesh has a copy per side of a crease), its faces grouped into
    // the parts that share points; each part closed when every edge lies between exactly two faces.
    const int nv = m.m_V.Count();
    if (nv == 0 || m.m_F.Count() == 0) return nullptr;
    ON_BoundingBox mb;
    for (int i = 0; i < nv; ++i) mb.Set(m.Vertex(i), mb.IsValid());
    const double q = std::max(mb.Diagonal().Length() * 1e-9, 1e-12);
    std::map<std::array<long long, 3>, int> where;
    std::vector<int> id(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint p = m.Vertex(i);
        const std::array<long long, 3> k = {std::llround(p.x / q), std::llround(p.y / q), std::llround(p.z / q)};
        id[size_t(i)] = where.emplace(k, int(where.size())).first->second;
    }
    std::vector<int> up(where.size());
    for (size_t i = 0; i < up.size(); ++i) up[i] = int(i);
    auto root = [&](int x) {
        while (up[size_t(x)] != x) x = up[size_t(x)] = up[size_t(up[size_t(x)])];
        return x;
    };
    struct Tri {
        std::array<int, 3> v;
        std::array<ON_3dPoint, 3> p;
    };
    std::vector<Tri> tris;
    for (int f = 0; f < m.m_F.Count(); ++f) {
        const ON_MeshFace& face = m.m_F[f];
        auto add = [&](int a, int b, int c) {
            Tri t{{id[size_t(a)], id[size_t(b)], id[size_t(c)]}, {ON_3dPoint(m.Vertex(a)), ON_3dPoint(m.Vertex(b)), ON_3dPoint(m.Vertex(c))}};
            if (t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[0] == t.v[2]) return;
            up[size_t(root(t.v[1]))] = root(t.v[0]);
            up[size_t(root(t.v[2]))] = root(t.v[0]);
            tris.push_back(t);
        };
        add(face.vi[0], face.vi[1], face.vi[2]);
        if (face.IsQuad()) add(face.vi[0], face.vi[2], face.vi[3]);
    }
    if (tris.empty()) return nullptr;
    std::map<int, std::shared_ptr<GridMeshBody>> parts;
    std::map<int, std::map<std::uint64_t, int>> edgeUse;
    for (const Tri& t : tris) {
        const int r = root(t.v[0]);
        auto& b = parts[r];
        if (!b) b = std::make_shared<GridMeshBody>(), b->band = std::max(band, 1e-9);
        b->tris.push_back(t.p);
        for (int k = 0; k < 3; ++k) ++edgeUse[r][edgeKey(t.v[size_t(k)], t.v[size_t((k + 1) % 3)])];
    }
    auto u = std::make_shared<UnionBody>();
    for (auto& [r, b] : parts) {
        b->closed = true;
        for (const auto& [e, n] : edgeUse[r]) b->closed = b->closed && n == 2;
        b->build();
        if (b->closed) b->fill();
        b->measureSteps();
        u->bbox.Union(b->bbox);
        u->parts.push_back(b);
    }
    if (u->parts.size() == 1) return u->parts.front();
    return u;
}

ph::BodyPtr clothFloorBody(const ON_Plane& plane)
{
    auto b = std::make_shared<FloorBody>();
    b->plane = plane;
    return b;
}

ph::BodyPtr clothBodyOf(const std::shared_ptr<const ON_Geometry>& g, double tol, double band, std::string* kind)
{
    if (!g) return nullptr;
    auto say = [&](const char* k) {
        if (kind) *kind = k;
    };
    tol = std::max(tol, 1e-9);
    if (auto s = sdfOf(*g)) {
        auto b = std::make_shared<SdfBody>();
        b->tree = s->tree;
        b->toWorld = s->toWorld;
        b->toTree = s->toWorld;
        if (!b->toTree.Invert()) return nullptr;
        // A uniform scale: lengths in the tree times this are world lengths.
        ON_3dVector x(1, 0, 0);
        x.Transform(s->toWorld);
        b->scale = x.Length() > 0 ? x.Length() : 1;
        const ON_BoundingBox tb = sdfBounds(s->tree);
        if (!tb.IsValid()) return nullptr;
        for (int i = 0; i < 8; ++i) {
            ON_3dPoint c = tb.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1);
            c.Transform(s->toWorld);
            b->bbox.Set(c, b->bbox.IsValid());
        }
        b->eps = std::max(b->bbox.Diagonal().Length() * 1e-4, tol);
        say("sdf");
        return b;
    }
    std::shared_ptr<const ON_Brep> keep;
    const ON_Brep* brep = ON_Brep::Cast(g.get());
    if (!brep) {
        if (const auto* e = ON_Extrusion::Cast(g.get())) keep.reset(e->BrepForm()), brep = keep.get();
        else if (const auto* sf = ON_Surface::Cast(g.get())) keep.reset(sf->BrepForm()), brep = keep.get();
    }
    if (brep) {
        ON_Sphere sp;
        if (brepIsSphere(*brep, tol, sp)) {
            say("sphere");
            return ph::sphereBody(sp.Center(), sp.Radius());
        }
        ON_Plane f;
        ON_Interval iv[3];
        if (brepIsBox(*brep, ON_Plane::World_xy, tol, f, iv)) {
            say("box");
            return ph::boxBody(f, iv[0], iv[1], iv[2]);
        }
        ON_3dPoint base;
        ON_3dVector axis;
        double r = 0;
        if (brepIsCylinder(*brep, tol, base, axis, r)) {
            say("cylinder");
            return ph::cylinderBody(base, axis, r);
        }
        std::unique_ptr<ON_Mesh> m = meshOfBrep(*brep, tol);
        if (!m || m->m_F.Count() == 0) return nullptr;
        say("mesh");
        return clothMeshBody(*m, band);
    }
    // Card 68A: a SubD by its smooth surface subdivided twice (its display mesh may be many times finer than a body needs).
    if (const auto* sd = ON_SubD::Cast(g.get())) {
        const ON_Mesh m = subdSurfaceMesh(*sd, 2);
        if (m.m_F.Count() == 0) return nullptr;
        say("mesh");
        return clothMeshBody(m, band);
    }
    if (auto m = meshOfObject(g); m && m->m_F.Count() > 0) {
        say("mesh");
        return clothMeshBody(*m, band);
    }
    return nullptr;
}

std::vector<ph::BodyPtr> clothSupportBodies(const ClothParams& p)
{
    std::vector<ph::BodyPtr> out;
    for (const ClothSupport& s : p.supports) {
        if (!s.visible) continue;
        // WEINKLE's rotation (Euler XYZ in its y-up frame) as our axes: its x, its up (y) and its z, turned to z up.
        ON_Xform rx, ry, rz;
        rx.Rotation(s.rotation.x, ON_3dVector::XAxis, ON_3dPoint::Origin);
        ry.Rotation(s.rotation.y, ON_3dVector::YAxis, ON_3dPoint::Origin);
        rz.Rotation(s.rotation.z, ON_3dVector::ZAxis, ON_3dPoint::Origin);
        const ON_Xform r = rx * ry * rz;
        auto zUp = [](const ON_3dVector& v) { return ON_3dVector(v.x, -v.z, v.y); };
        ON_3dVector ex = zUp(r * ON_3dVector::XAxis), up = zUp(r * ON_3dVector::YAxis), ez = zUp(r * ON_3dVector::ZAxis);
        ex.Unitize(), up.Unitize(), ez.Unitize();
        // size: x along its x, y along its z (our y), z along its up.
        if (s.type == "box") {
            ON_Plane f(s.position, ex, -ez);
            out.push_back(ph::boxBody(f, ON_Interval(-s.size.x / 2, s.size.x / 2), ON_Interval(-s.size.y / 2, s.size.y / 2),
                                      ON_Interval(-s.size.z / 2, s.size.z / 2)));
        } else if (s.type == "cylinder") {
            out.push_back(ph::cylinderBody(s.position - up * (s.size.z / 2), up * s.size.z, std::min(s.size.x, s.size.y) / 2));
        } else {
            out.push_back(ph::sphereBody(s.position, (s.size.x + s.size.y + s.size.z) / 6));
        }
    }
    return out;
}

// ---- the goals ---------------------------------------------------------------------------------------------------------------

namespace cloth {

double stretchStrength(double stiffness) { return 0.42 + 0.44 * std::clamp(stiffness, 0.2, 1.0); }
double bendStrength(double stiffness) { return 0.06 * (0.45 + 0.35 * std::clamp(stiffness, 0.2, 1.0)); }

ON_3dVector loadOf(double force, double cell) { return ON_3dVector(0, 0, force / 120.0 * 0.02 * cell); }

ph::GoalPtr stretch(const std::vector<ON_3dPoint>& points, const std::vector<std::pair<int, int>>& edges, const std::vector<double>& rest,
                    std::shared_ptr<const ClothScale> scale, double strength, const std::vector<double>& stiffness)
{
    if (points.empty() || edges.empty()) return nullptr;
    auto g = std::make_shared<StretchGoal>();
    g->kind = "Stretch";
    g->strength = std::max(strength, 0.0);
    g->start = points;
    g->edges = edges;
    g->rest = rest;
    g->degree.assign(points.size(), 0);
    for (const auto& [a, b] : edges) ++g->degree[size_t(a)], ++g->degree[size_t(b)];
    g->scale = std::move(scale);
    if (stiffness.size() == edges.size()) g->stiff = stiffness, g->squash = kFabricSquash;
    return g;
}

ph::GoalPtr bend(const std::vector<ON_3dPoint>& points, const std::vector<std::array<int, 3>>& triangles, double strength,
                 std::shared_ptr<const ClothScale> scale)
{
    auto g = std::make_shared<BendGoal>();
    g->scale = std::move(scale);
    g->kind = "Hinge";
    g->strength = std::max(strength, 0.0);
    g->start = points;
    std::unordered_map<std::uint64_t, std::array<int, 3>> first;  // edge -> (a, b, tip) as the first triangle has it
    for (const auto& t : triangles)
        for (int k = 0; k < 3; ++k) {
            const int a = t[size_t(k)], b = t[size_t((k + 1) % 3)], c = t[size_t((k + 2) % 3)];
            const std::uint64_t key = edgeKey(a, b);
            auto it = first.find(key);
            if (it == first.end()) first[key] = {a, b, c};
            else {
                g->hinges.push_back({it->second[0], it->second[1], it->second[2], c});
                g->rest.push_back(points[size_t(it->second[2])].DistanceTo(points[size_t(c)]));
            }
        }
    if (g->hinges.empty()) return nullptr;
    return g;
}

ph::GoalPtr bendLinear(const std::vector<ON_3dPoint>& points, const std::vector<ON_3dPoint>& flat, const std::vector<std::array<int, 3>>& triangles,
                       double strength)
{
    auto g = std::const_pointer_cast<ph::Goal>(bend(points, triangles, strength));
    if (!g || flat.size() != points.size()) return g;
    auto& b = static_cast<BendGoal&>(*g);
    auto cot = [](const ON_3dVector& a, const ON_3dVector& c) {
        const double s = ON_CrossProduct(a, c).Length();
        return s > 1e-15 ? (a * c) / s : 0.0;
    };
    for (const auto& h : b.hinges) {
        // x0, x1 the edge, x2, x3 the tips.
        const ON_3dPoint x0 = flat[size_t(h[0])], x1 = flat[size_t(h[1])], x2 = flat[size_t(h[2])], x3 = flat[size_t(h[3])];
        const ON_3dVector e0 = x1 - x0, e1 = x2 - x0, e2 = x3 - x0, e3 = x2 - x1, e4 = x3 - x1;
        const double c01 = cot(e0, e1), c02 = cot(e0, e2), c03 = cot(-e0, e3), c04 = cot(-e0, e4);
        b.K.push_back({c03 + c04, c01 + c02, -c01 - c03, -c02 - c04});
    }
    return g;
}

ph::GoalPtr seam(const std::vector<std::pair<ON_3dPoint, ON_3dPoint>>& pairs, double strength, int ramp)
{
    if (pairs.empty()) return nullptr;
    auto g = std::make_shared<SeamGoal>();
    g->kind = "Seam";
    g->strength = std::max(strength, 0.0);
    g->ramp = std::max(ramp, 0);
    for (const auto& [a, b] : pairs) g->start.push_back(a), g->start.push_back(b);
    return g;
}

ph::GoalPtr selfCollide(const std::vector<ON_3dPoint>& points, const std::vector<std::pair<int, int>>& links,
                        const std::vector<std::pair<int, int>>& joined, double thickness)
{
    if (points.size() < 2 || !(thickness > 0)) return nullptr;
    auto g = std::make_shared<SelfCollideGoal>();
    g->kind = "SelfCollide";
    g->hard = true;
    g->strength = 1;
    g->thickness = thickness;
    g->start = points;
    const size_t n = points.size();
    // A seam's two sides (`joined`) as one node.
    std::vector<int> up(n);
    for (size_t i = 0; i < n; ++i) up[i] = int(i);
    auto root = [&](int x) {
        while (up[size_t(x)] != x) x = up[size_t(x)] = up[size_t(up[size_t(x)])];
        return x;
    };
    std::vector<std::pair<int, int>> edges;
    for (const auto& [a, b] : links)
        if (a >= 0 && b >= 0 && size_t(a) < n && size_t(b) < n && a != b) edges.push_back({a, b});
    for (const auto& [a, b] : joined)
        if (a >= 0 && b >= 0 && size_t(a) < n && size_t(b) < n) up[size_t(root(b))] = root(a);
    g->node.resize(n);
    std::map<int, int> nodeOf;
    for (size_t i = 0; i < n; ++i) g->node[i] = nodeOf.emplace(root(int(i)), int(nodeOf.size())).first->second;
    std::vector<std::vector<int>> adj(nodeOf.size());
    for (const auto& [a, b] : edges) {
        const int x = g->node[size_t(a)], y = g->node[size_t(b)];
        if (x != y) adj[size_t(x)].push_back(y), adj[size_t(y)].push_back(x);
    }
    g->nearby.resize(adj.size());
    for (size_t x = 0; x < adj.size(); ++x) {
        std::vector<int>& v = g->nearby[x];
        for (int y : adj[x]) {
            v.push_back(y);
            for (int z : adj[size_t(y)]) v.push_back(z);
        }
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
    }
    return g;
}

std::vector<double> edgeStiffness(const ClothPieceMesh& pm)
{
    std::vector<double> out;
    const garment::Fabric* f = pm.fabric.empty() ? nullptr : garment::findFabric(pm.fabric);
    if (!f) return out;
    out.reserve(pm.edges.size());
    for (const auto& [a, b] : pm.edges) {
        double ua = 0, va = 0, ub = 0, vb = 0;
        pm.plane.ClosestPointTo(pm.flat[size_t(a)], &ua, &va);
        pm.plane.ClosestPointTo(pm.flat[size_t(b)], &ub, &vb);
        out.push_back(garment::fabricEdgeStiffness(*f, std::atan2(vb - va, ub - ua) - pm.grain));
    }
    return out;
}

}  // namespace cloth

// ---- the simulation ----------------------------------------------------------------------------------------------------------

namespace {
constexpr int kSeamRamp = 150;
constexpr double kSeamWeight = 8;
constexpr double kLoadWeight = 0.005;
constexpr double kFriction = 4;
constexpr double kFabricBend = 0.05;    // card 68A: the linear bending's strength at a bending length of 1.6 cm
constexpr double kPinPatch = 1;         // card 68A: a pin's neighbours held this strongly (soft)
constexpr double kSelfThickness = 0.8;   // card 68A: the least self-collision thickness, in cells (more than 1/sqrt 3: a point cannot slip through a triangle's middle)
}  // namespace

std::string ClothStatus::line() const
{
    char b[256];
    int open = 0;
    for (const SeamGap& s : seamGaps) open += s.open;
    std::snprintf(b, sizeof b, "%d particles, energy %.3g, max stretch %.1f%%, %s%s", particles, energy, maxStretch * 100,
                  diverged ? "flown apart" : atRest ? "at rest" : "moving", open ? (", " + std::to_string(open) + " seams open").c_str() : "");
    return b;
}

bool ClothSim::setup(const Document& doc, const ClothRunOptions& o, std::string* why)
{
    m_doc = &doc;
    m_o = o;
    m_grab = -1;
    m_mesh = meshPattern(doc, clothCellSize(doc, o.params.meshDensity));
    if (m_mesh.pieces.empty()) {
        if (why) *why = m_mesh.problems.empty() ? "There are no pattern pieces (Pattern makes one from a closed planar curve)." : m_mesh.problems.front();
        return false;
    }
    m_scale.clear();
    for (const ClothPieceMesh& p : m_mesh.pieces) {
        auto s = std::make_shared<ClothScale>();
        s->now = std::clamp(p.shrink, 0.6, 1.4);
        s->target = s->now;
        m_scale.push_back(s);
    }
    // The bodies: the supports, and the model's solids (or those given).
    m_bodies = clothSupportBodies(o.params);
    m_bodyKinds.assign(m_bodies.size(), "support");
    // Card 68A: 0.6 of a cell (63B had four): a closed body tells a point deep inside it by counting crossings now, and a
    // narrower band looks at far fewer triangles (the collision acts within a quarter of a cell, the friction 1.5 times that).
    const double band = 0.6 * m_mesh.cell;
    std::vector<const Object*> objs;
    if (o.collideAll) {
        for (const Object& ob : doc.objects())
            if (doc.isVisible(ob) && !ob.pattern && !pieceOfProxy(doc, ob) && !isClothResult(ob) && !ON_Curve::Cast(ob.geometry.get())) objs.push_back(&ob);
    } else
        for (ObjectId id : o.obstacles)
            if (const Object* ob = doc.find(id)) objs.push_back(ob);
    for (const Object* ob : objs) {
        std::string kind;
        if (auto b = clothBodyOf(ob->geometry, doc.absoluteTolerance(), band, &kind)) m_bodies.push_back(b), m_bodyKinds.push_back(kind);
    }
    // Card 63C: each piece from where its last result lies.
    if (o.fromLast)
        for (ClothPieceMesh& pm : m_mesh.pieces)
            if (const Object* r = clothResultOf(doc, pm.uuid))
                if (const ON_Mesh* m = ON_Mesh::Cast(r->geometry.get())) {
                    std::vector<ON_3dPoint> from;
                    if (clothStartFromLast(pm, *m, from)) pm.placed = std::move(from);
                }
    // Card 68A: a piece with a fabric starts a hair off flat (a tenth of a cell along its normal, the same each run): a flat
    // panel hanging straight is a balance gravity alone never leaves, real cloth buckles into folds.
    if (!o.fromLast)
        for (ClothPieceMesh& pm : m_mesh.pieces) {
            if (pm.fabric.empty() || pm.rigid || pm.placed.size() < 3) continue;
            const ON_Mesh mesh = pm.mesh(pm.placed);
            for (size_t k = 0; k < pm.placed.size(); ++k) {
                const ON_3dVector n = mesh.HasVertexNormals() && int(k) < mesh.m_N.Count() ? ON_3dVector(mesh.m_N[int(k)]) : ON_3dVector::ZAxis;
                const double r = std::sin(double(k) * 12.9898 + 78.233) * 43758.5453;
                pm.placed[k] = pm.placed[k] + n * (0.1 * m_mesh.cell * (2 * (r - std::floor(r)) - 1));
            }
        }
    makeGoals(nullptr);
    return true;
}

void ClothSim::makeGoals(const ph::Solver* previous)
{
    const ClothParams& p = m_o.params;
    const double h = m_mesh.cell;
    std::vector<ph::GoalPtr> goals;
    m_friction.clear();
    std::vector<size_t> stretchGoal(m_mesh.pieces.size());
    std::vector<ON_3dPoint> clothPoints;
    // Card 68A: per cloth point its friction (the fabric's), the cloth's edges and each piece's first point among them.
    std::vector<double> clothFriction;
    std::vector<std::pair<int, int>> clothLinks;
    std::vector<int> clothBase(m_mesh.pieces.size(), -1);
    double fabricThickness = 0;
    const double mm = m_doc ? ON::UnitScale(ON::LengthUnitSystem::Millimeters, m_doc->units()) : 1;
    m_selfGoal = size_t(-1);
    for (size_t i = 0; i < m_mesh.pieces.size(); ++i) {
        const ClothPieceMesh& pm = m_mesh.pieces[i];
        const garment::Fabric* fab = pm.fabric.empty() ? nullptr : garment::findFabric(pm.fabric);
        stretchGoal[i] = goals.size();
        {
            auto sg = std::const_pointer_cast<ph::Goal>(
                cloth::stretch(pm.placed, pm.edges, pm.edgeLength, m_scale[i], cloth::stretchStrength(p.stiffness), cloth::edgeStiffness(pm)));
            sg->source = std::make_shared<ON_Mesh>(pm.mesh(pm.placed));  // a Solver node gives the piece back draped
            goals.push_back(sg);
        }
        const Object* po = m_doc ? m_doc->find(pm.object) : nullptr;
        const std::vector<PatternPin> pins = po && po->pattern ? po->pattern->pins : std::vector<PatternPin>{};
        if (pm.rigid) {
            if (pins.empty()) {
                // WEINKLE's frame: held where it is placed.
                for (const ON_3dPoint& q : pm.placed) goals.push_back(ph::anchor(q, q, 10, true));
                continue;
            }
            goals.push_back(ph::rigid(pm.placed, 10));
        } else {
            // Card 68A: a fabric's bending is linear in the fold, its strength by the bending length.
            if (fab) {
                // The bending of a discrete hinge grows with the cell: scaled to the 1 cm cell the strength was set at.
                const double perCell = std::clamp(std::pow(10 * mm / std::max(h, 1e-12), 2.0), 0.05, 4.0);
                if (auto b = cloth::bendLinear(pm.placed, pm.flat, pm.triangles, kFabricBend * garment::fabricBendFactor(*fab) * perCell))
                    goals.push_back(b);
            } else if (auto b = cloth::bend(pm.placed, pm.triangles, cloth::bendStrength(p.stiffness), m_scale[i]))
                goals.push_back(b);
            clothBase[i] = int(clothPoints.size());
            for (const auto& [a, b] : pm.edges) clothLinks.push_back({clothBase[i] + a, clothBase[i] + b});
            clothPoints.insert(clothPoints.end(), pm.placed.begin(), pm.placed.end());
            clothFriction.insert(clothFriction.end(), pm.placed.size(), fab ? garment::fabricFrictionFactor(*fab) : 1.0);
            if (fab) fabricThickness = std::max(fabricThickness, fab->thickness * mm);
        }
        // Card 68A: a piece without a force of its own hangs by its fabric's weight.
        const double force = pm.force != 0 ? pm.force : fab && !pm.rigid ? garment::fabricForce(*fab) : 0.0;
        if (std::fabs(force) > 0) goals.push_back(ph::load(pm.placed, cloth::loadOf(force, h), kLoadWeight));
        // Pins: the piece's point nearest each pin (where it is placed), held at the pin. Card 68A: its neighbours on the
        // cloth held softly where they lie round it (a pin holds a little patch, as a clip does: the weight no longer hangs
        // from one point, so the edges beside it stretch far less).
        for (const PatternPin& pin : pins) {
            size_t best = 0;
            double bd = ON_DBL_MAX;
            for (size_t k = 0; k < pm.placed.size(); ++k)
                if (pm.placed[k].DistanceTo(pin.target) < bd) bd = pm.placed[k].DistanceTo(pin.target), best = k;
            goals.push_back(ph::anchor(pm.placed[best], pin.target, 10, true));
            if (m_o.pinPatch && !pm.rigid) {
                const ON_3dVector shift = pin.target - pm.placed[best];
                for (const auto& [a, b] : pm.edges) {
                    const int other = size_t(a) == best ? b : size_t(b) == best ? a : -1;
                    if (other >= 0) goals.push_back(ph::anchor(pm.placed[size_t(other)], pm.placed[size_t(other)] + shift, kPinPatch, false));
                }
            }
        }
        if (m_o.pressure != 0 && !pm.rigid) {
            auto mesh = std::make_shared<ON_Mesh>(pm.mesh(pm.placed));
            for (auto& g : ph::meshGoals("Pressure", mesh, m_o.pressure * 0.02 / std::max(h, 1e-12), kLoadWeight)) goals.push_back(g);
        }
    }
    // Pins added while it ran.
    for (const auto& [startAt, target] : m_runPins) goals.push_back(ph::anchor(startAt, target, 10, true));
    // Seams, ramped in.
    for (const ClothSeamPairs& s : m_mesh.seams) {
        std::vector<std::pair<ON_3dPoint, ON_3dPoint>> pairs;
        for (const auto& q : s.pairs)
            pairs.push_back({m_mesh.pieces[size_t(q[0])].placed[size_t(q[1])], m_mesh.pieces[size_t(q[2])].placed[size_t(q[3])]});
        auto g = std::const_pointer_cast<ph::Goal>(cloth::seam(pairs, kSeamWeight * std::clamp(p.seamStrength, 0.0, 1.0) * std::clamp(s.strength, 0.0, 1.0), kSeamRamp));
        if (g) {
            static_cast<SeamGoal&>(*g).most = 2 * h;
            goals.push_back(g);
        }
    }
    // The floor and the bodies (hard: the cloth never ends inside them).
    const double gap = m_o.gap >= 0 ? m_o.gap : 0.25 * h;
    if (!clothPoints.empty()) {
        // Card 68A: cloth against cloth and itself (hard too), the seams' two sides as one.
        if (m_o.selfCollide) {
            std::vector<std::pair<int, int>> joined;
            for (const ClothSeamPairs& s : m_mesh.seams)
                for (const auto& q : s.pairs)
                    if (clothBase[size_t(q[0])] >= 0 && clothBase[size_t(q[2])] >= 0)
                        joined.push_back({clothBase[size_t(q[0])] + q[1], clothBase[size_t(q[2])] + q[3]});
            m_thickness = m_o.thickness > 0 ? m_o.thickness : std::max(fabricThickness, kSelfThickness * h);
            if (auto g = cloth::selfCollide(clothPoints, clothLinks, joined, m_thickness)) {
                m_selfGoal = goals.size();
                goals.push_back(g);
            }
        }
        if (m_selfGoal == size_t(-1)) m_thickness = 0;
        std::vector<ph::BodyPtr> touched = m_bodies;
        // Card 68A: the floor has friction too for cloth with a fabric preset (63B's cloth, without one, slides on it freely as
        // before). The floor itself stays the floor goal (no gap).
        std::vector<double> floorFriction(clothPoints.size(), 0.0);
        bool anyFabric = false;
        for (size_t i = 0; i < m_mesh.pieces.size(); ++i)
            if (clothBase[i] >= 0 && !m_mesh.pieces[i].fabric.empty())
                for (size_t k = 0; k < m_mesh.pieces[i].placed.size(); ++k)
                    floorFriction[size_t(clothBase[i]) + k] = clothFriction[size_t(clothBase[i]) + k], anyFabric = true;
        if (m_o.floor) {
            goals.push_back(ph::floorGoal(clothPoints, ON_Plane(ON_3dPoint(0, 0, m_o.floorZ), ON_3dVector::ZAxis), 1, true));
            if (anyFabric) touched.push_back(clothFloorBody(ON_Plane(ON_3dPoint(0, 0, m_o.floorZ), ON_3dVector::ZAxis)));
        }
        for (size_t bi = 0; bi < touched.size(); ++bi) {
            const ph::BodyPtr& b = touched[bi];
            const bool isFloor = bi >= m_bodies.size();
            if (!isFloor) goals.push_back(ph::collideBody(clothPoints, b, gap, 1, true));
            auto f = std::make_shared<FrictionGoal>();
            f->kind = "Friction";
            f->force = true;
            f->strength = kFriction;
            f->start = clothPoints;
            f->body = b;
            f->margin = isFloor ? 0.5 * gap : gap;
            f->scale = isFloor ? floorFriction : clothFriction;
            f->reach = b->box();
            const double r = 2 * gap + 1e-9;
            f->reach.m_min = f->reach.m_min - ON_3dVector(r, r, r), f->reach.m_max = f->reach.m_max + ON_3dVector(r, r, r);
            auto st = std::make_shared<ClothFriction>();
            st->body = b, st->margin = gap, st->reach = f->reach;
            f->state = st;
            m_friction.push_back({goals.size(), st});
            goals.push_back(f);
        }
    }
    ph::Settings st;
    // WEINKLE's damping is what a particle keeps of its speed each frame, over its three substeps: per iteration its cube root.
    st.momentum = std::clamp(std::pow(std::clamp(p.damping, 0.0, 1.0), 1.0 / 3), 0.0, 0.995);
    st.threshold = 2e-5 * h;
    st.tolerance = 1e-6 * h;
    m_solver.setup(goals, st, previous);
    // Which particle each piece's point is: the stretch goal lists them all in order.
    m_particle.assign(m_mesh.pieces.size(), {});
    m_owner.assign(m_solver.positions().size(), {size_t(-1), -1});
    for (size_t i = 0; i < m_mesh.pieces.size(); ++i) {
        m_particle[i] = m_solver.indices(stretchGoal[i]);
        for (size_t k = 0; k < m_particle[i].size(); ++k)
            if (m_owner[size_t(m_particle[i][k])].second < 0) m_owner[size_t(m_particle[i][k])] = {i, int(k)};
    }
}

void ClothSim::holdFriction()
{
    // Static friction: a point that has just come to touch the body is held where it touched; one that does not touch
    // it is free (its anchor follows it); one pulled more than 0.6 of a cell from its anchor slips (the anchor
    // dragged after it, that far behind).
    const auto& pos = m_solver.positions();
    const double slip = 0.6 * m_mesh.cell;
    for (auto& [g, st] : m_friction) {
        if (g >= m_solver.goals().size() || !st->body) continue;
        const std::vector<int>& idx = m_solver.indices(g);
        const bool fresh = st->anchor.size() != idx.size();
        st->anchor.resize(idx.size());
        st->touching.resize(idx.size(), 0);
        for (size_t i = 0; i < idx.size(); ++i) {
            const ON_3dPoint p = pos[size_t(idx[i])];
            ON_3dPoint c;
            ON_3dVector n;
            const bool touch = st->reach.IsPointIn(p) && st->body->distance(p, c, n) <= 1.5 * st->margin + 1e-9;
            if (fresh || !touch || !st->touching[i]) st->anchor[i] = p;
            else if (st->anchor[i].DistanceTo(p) > slip) st->anchor[i] = p + (st->anchor[i] - p) * (slip / st->anchor[i].DistanceTo(p));
            st->touching[i] = touch;
        }
    }
}

void ClothSim::ease()
{
    for (auto& s : m_scale) {
        const double now = s->now.load();
        if (now == s->target) continue;
        const double next = std::fabs(s->target - now) < 1e-4 ? s->target : now + (s->target - now) * 0.1;
        s->now.store(next);
    }
}

ph::RunReport ClothSim::run(const ph::RunLimit& limit)
{
    ph::RunLimit l = limit;
    holdFriction();
    l.stop = [this, stop = limit.stop] {
        ease();
        holdFriction();
        return stop && stop();
    };
    // While a shrink is still easing, the run does not count as at rest.
    ph::RunReport total;
    for (;;) {
        ph::RunReport r = m_solver.solve(l);
        total.iterations += r.iterations;
        total.stoppedBy = r.stoppedBy;
        total.lastMove = r.lastMove;
        bool easing = false;
        for (const auto& s : m_scale) easing = easing || s->now.load() != s->target;
        if (r.stoppedBy != "rest" || !easing) break;
        ease();
        l.steps = limit.steps - total.iterations;
        if (l.steps <= 0) {
            total.stoppedBy = "steps";
            break;
        }
    }
    return total;
}

ph::RunReport ClothSim::frame(double seconds)
{
    const auto t0 = std::chrono::steady_clock::now();
    ease();
    ph::RunReport total;
    total.stoppedBy = "time";
    double perIteration = 0;
    for (;;) {
        // A few iterations at a time (the solver looks at the clock only every 16), as many as fit in the time.
        const double used = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const long long chunk = perIteration > 0 ? std::clamp<long long>((long long)((seconds - used) / perIteration), 1, 16) : 1;
        ph::RunLimit l;
        l.steps = chunk;
        holdFriction();
        const ph::RunReport r = m_solver.solve(l);
        total.iterations += r.iterations;
        total.lastMove = r.lastMove;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        perIteration = total.iterations > 0 ? now / double(total.iterations) : 0;
        if (r.stoppedBy == "rest" || r.stoppedBy == "diverged") {
            total.stoppedBy = r.stoppedBy;
            break;
        }
        if (now + perIteration > seconds) break;
    }
    m_frameMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    m_frameIterations = int(total.iterations);
    return total;
}

void ClothSim::reset()
{
    m_runPins.clear();
    m_grab = -1;
    for (size_t i = 0; i < m_scale.size(); ++i) {
        const double s = std::clamp(m_mesh.pieces[i].shrink, 0.6, 1.4);
        m_scale[i]->now = s, m_scale[i]->target = s;
    }
    makeGoals(nullptr);
}

void ClothSim::setParams(const ClothParams& p)
{
    ClothRunOptions o = m_o;
    o.params = p;
    setOptions(o);
}

void ClothSim::setOptions(const ClothRunOptions& o)
{
    const bool remesh = std::fabs(o.params.meshDensity - m_o.params.meshDensity) > 1e-9;
    if (remesh && m_doc) {
        setup(*m_doc, o, nullptr);
        return;
    }
    m_o.params = o.params;
    m_o.floor = o.floor, m_o.floorZ = o.floorZ, m_o.pressure = o.pressure, m_o.gap = o.gap;
    const ph::Solver previous = m_solver;
    makeGoals(&previous);
}

void ClothSim::setShrink(const ON_UUID& piece, double shrink)
{
    for (size_t i = 0; i < m_mesh.pieces.size(); ++i)
        if (m_mesh.pieces[i].uuid == piece) {
            m_mesh.pieces[i].shrink = std::clamp(shrink, 0.6, 1.4);
            m_scale[i]->target = m_mesh.pieces[i].shrink;
        }
}

int ClothSim::grab(const ON_Line& ray, double radius)
{
    const int p = m_solver.nearest(ray, radius);
    if (p < 0) return -1;
    const ON_3dPoint at = m_solver.positions()[size_t(p)];
    m_dragPlane = ph::dragPlane(ray, at);
    m_solver.release();
    m_solver.grab(p, at);
    m_grab = p;
    return p;
}

void ClothSim::drag(const ON_Line& ray)
{
    ON_3dPoint t;
    if (m_grab >= 0 && ph::dragTarget(ray, m_dragPlane, t)) dragTo(t);
}

void ClothSim::dragTo(const ON_3dPoint& target)
{
    if (m_grab < 0) return;
    if (m_solver.grabs().empty()) m_solver.grab(m_grab, target);
    else m_solver.moveGrab(0, target);
}

void ClothSim::release()
{
    m_solver.release();
    m_grab = -1;
}

bool ClothSim::pinNear(const ON_3dPoint& p, ON_UUID* piece, ON_3dPoint* at)
{
    int best = -1;
    double bd = ON_DBL_MAX;
    const auto& pos = m_solver.positions();
    for (size_t i = 0; i < pos.size(); ++i)
        if (m_owner[i].second >= 0 && !m_mesh.pieces[m_owner[i].first].rigid && pos[i].DistanceTo(p) < bd) bd = pos[i].DistanceTo(p), best = int(i);
    if (best < 0) return false;
    const ON_3dPoint now = pos[size_t(best)];
    const ON_3dPoint startAt = m_solver.starts()[size_t(best)];
    m_runPins.push_back({startAt, now});
    m_solver.addGoal(ph::anchor(startAt, now, 10, true));
    if (piece) *piece = m_mesh.pieces[m_owner[size_t(best)].first].uuid;
    if (at) *at = now;
    return true;
}

bool ClothSim::pin(const ON_Line& ray, double radius, ON_UUID* piece, ON_3dPoint* at)
{
    const int p = m_solver.nearest(ray, radius);
    if (p < 0) return false;
    return pinNear(m_solver.positions()[size_t(p)], piece, at);
}

std::vector<ON_3dPoint> ClothSim::piecePoints(size_t piece) const
{
    std::vector<ON_3dPoint> out;
    if (piece >= m_particle.size()) return out;
    for (int i : m_particle[piece]) out.push_back(m_solver.positions()[size_t(i)]);
    return out;
}

std::vector<ON_Mesh> ClothSim::meshes() const
{
    std::vector<ON_Mesh> out;
    for (size_t i = 0; i < m_mesh.pieces.size(); ++i) out.push_back(m_mesh.pieces[i].mesh(piecePoints(i)));
    return out;
}

ClothStatus ClothSim::status() const
{
    ClothStatus s;
    s.particles = int(m_solver.positions().size());
    s.pieces = int(m_mesh.pieces.size());
    s.seams = int(m_mesh.seams.size());
    s.bodies = int(m_bodies.size());
    s.bodyKinds = m_bodyKinds;
    s.iterations = m_solver.iterations();
    s.energy = m_solver.energy();
    s.atRest = m_solver.atRest();
    s.diverged = m_solver.diverged();
    s.frameMs = m_frameMs;
    s.frameIterations = m_frameIterations;
    const auto& pos = m_solver.positions();
    double sum = 0;
    int n = 0;
    for (size_t i = 0; i < m_mesh.pieces.size(); ++i) {
        const ClothPieceMesh& pm = m_mesh.pieces[i];
        s.triangles += int(pm.triangles.size());
        if (pm.rigid) continue;
        const double sc = m_scale[i]->now.load();
        for (size_t e = 0; e < pm.edges.size(); ++e) {
            const double rest = pm.edgeLength[e] * sc;
            if (!(rest > 0)) continue;
            const double len = pos[size_t(m_particle[i][size_t(pm.edges[e].first)])].DistanceTo(pos[size_t(m_particle[i][size_t(pm.edges[e].second)])]);
            const double st = len / rest - 1;
            s.maxStretch = std::max(s.maxStretch, st);
            sum += std::fabs(st), ++n;
        }
    }
    s.meanStretch = n ? sum / n : 0;
    for (const ClothSeamPairs& sp : m_mesh.seams) {
        ClothStatus::SeamGap g;
        g.name = sp.name;
        for (const auto& q : sp.pairs) {
            const ON_3dPoint a = pos[size_t(m_particle[size_t(q[0])][size_t(q[1])])], b = pos[size_t(m_particle[size_t(q[2])][size_t(q[3])])];
            if (a.DistanceTo(b) >= g.gap) g.gap = a.DistanceTo(b), g.where = (a + b) / 2;
        }
        g.open = g.gap > 0.1 * m_mesh.cell;
        s.seamGaps.push_back(g);
    }
    // Card 68A: cloth points nearer each other than half the thickness (not neighbours): a fold through another.
    s.thickness = m_thickness;
    if (m_selfGoal < m_solver.goals().size())
        if (const auto* g = dynamic_cast<const SelfCollideGoal*>(m_solver.goals()[m_selfGoal].get())) {
            std::vector<ON_3dPoint> p;
            for (int k : m_solver.indices(m_selfGoal)) p.push_back(pos[size_t(k)]);
            s.selfContacts = g->contacts(p.data(), 0.5 * g->thickness);
        }
    return s;
}

// ---- the result in the document ---------------------------------------------------------------------------------------------------

bool isClothResult(const Object& o)
{
    for (const auto& [k, v] : o.userStrings)
        if (k == kClothOfKey) return true;
    return false;
}

const Object* clothResultOf(const Document& doc, const ON_UUID& piece)
{
    char u[37];
    const std::string id = ON_UuidToString(piece, u);
    for (const Object& o : doc.objects())
        for (const auto& [k, v] : o.userStrings)
            if (k == kClothOfKey && v == id) return &o;
    return nullptr;
}

std::vector<ObjectId> applyClothResult(Document& doc, const ClothSim& sim, const std::vector<std::pair<ON_UUID, ON_3dPoint>>& newPins)
{
    std::vector<ObjectId> out;
    int layer = -1;
    for (size_t i = 0; i < doc.layers().size(); ++i)
        if (doc.layers()[i].name == kClothLayer && doc.layers()[i].parent < 0) layer = int(i);
    if (layer < 0) {
        Layer l;
        l.name = kClothLayer;
        l.color = ON_Color(150, 110, 90);
        layer = doc.addLayer(l);
    }
    std::vector<ON_Mesh> meshes = sim.meshes();
    for (size_t i = 0; i < meshes.size(); ++i) {
        const ClothPieceMesh& pm = sim.meshing().pieces[i];
        // Card 63C: the flat places kept (texture coordinates in the piece's plane).
        ON_Mesh& mesh = meshes[i];
        mesh.m_T.SetCount(0);
        for (const ON_3dPoint& f : pm.flat) {
            double u = 0, v = 0;
            pm.plane.ClosestPointTo(f, &u, &v);
            mesh.m_T.Append(ON_2fPoint(float(u), float(v)));
        }
        ObjectId id = 0;
        if (const Object* old = clothResultOf(doc, pm.uuid)) {
            id = old->id;
            const bool stretchShown = clothStretchShown(*old);
            if (stretchShown) paintClothStretch(mesh, pm.shrink);
            doc.replace(id, mesh);
            if (stretchShown) writeClothStretch(doc, id);
        } else {
            id = doc.add(mesh, layer);
            if (!id) continue;
            char u[37];
            doc.setObjectUserStrings(id, {{kClothOfKey, ON_UuidToString(pm.uuid, u)}});
            doc.setObjectName(id, pm.name + " 布料");
        }
        doc.setObjectColor(id, pm.color);
        out.push_back(id);
    }
    // The run's parameters kept (supports as they were), and the pins clicked on while it ran.
    ClothParams p = clothParams(doc);
    const ClothParams& r = sim.options().params;
    if (p.meshDensity != r.meshDensity || p.seamStrength != r.seamStrength || p.stiffness != r.stiffness || p.damping != r.damping) {
        p.meshDensity = r.meshDensity, p.seamStrength = r.seamStrength, p.stiffness = r.stiffness, p.damping = r.damping;
        setClothParams(doc, p, "ClothSim");
    }
    for (const auto& [piece, at] : newPins)
        if (const Object* po = pieceByUuid(doc, piece)) addPin(doc, po->id, at);
    return out;
}

// ---- MCP --------------------------------------------------------------------------------------------------------------------------

ClothSimRun runCloth(Document& doc, const ClothRunOptions& o, long long steps, double seconds, bool keep)
{
    ClothSimRun r;
    const auto t0 = std::chrono::steady_clock::now();
    ClothSim sim;
    if (!sim.setup(doc, o, &r.why)) return r;
    ph::RunLimit l;
    l.steps = steps > 0 ? std::min<long long>(steps, 1000000) : 200000;
    l.seconds = seconds > 0 ? seconds : 60;
    r.report = sim.run(l);
    r.status = sim.status();
    r.residuals = sim.solver().residuals();
    if (keep) r.made = applyClothResult(doc, sim);
    r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    r.fromLast = o.fromLast;
    r.ok = true;
    for (const std::string& p : sim.meshing().problems) r.why += (r.why.empty() ? "" : "; ") + p;
    return r;
}

Info clothRunInfo(const ClothSimRun& r)
{
    Info o = Info::mapOf();
    o.set("ok", Info::of(r.ok));
    if (!r.why.empty()) o.set(r.ok ? "problems" : "error", Info::of(r.why));
    if (!r.ok) return o;
    const ClothStatus& s = r.status;
    o.set("stopped_by", Info::of(r.report.stoppedBy));
    o.set("iterations", Info::of(double(r.report.iterations)));
    o.set("seconds", Info::of(r.seconds));
    if (r.fromLast) o.set("from_last", Info::of(true));
    o.set("particles", Info::of(s.particles));
    o.set("triangles", Info::of(s.triangles));
    o.set("pieces", Info::of(s.pieces));
    o.set("energy", Info::of(s.energy));
    o.set("max_stretch", Info::of(s.maxStretch));
    o.set("mean_stretch", Info::of(s.meanStretch));
    o.set("at_rest", Info::of(s.atRest));
    o.set("diverged", Info::of(s.diverged));
    std::vector<Info> seams, open;
    for (const auto& g : s.seamGaps) {
        Info e = Info::mapOf();
        e.set("name", Info::of(g.name));
        e.set("gap", Info::of(g.gap));
        e.set("open", Info::of(g.open));
        if (g.open) {
            e.set("where", Info::of(g.where));
            open.push_back(Info::of(g.name));
        }
        seams.push_back(e);
    }
    o.set("seams", Info::listOf(seams));
    o.set("open_seams", Info::listOf(open));
    std::vector<Info> bodies;
    for (const std::string& k : s.bodyKinds) bodies.push_back(Info::of(k));
    o.set("bodies", Info::listOf(bodies));
    std::vector<Info> made;
    for (ObjectId id : r.made) made.push_back(Info::of(double(id)));
    o.set("result_objects", Info::listOf(made));
    std::vector<Info> res;
    for (const auto& x : r.residuals) {
        Info e = Info::mapOf();
        e.set("kind", Info::of(x.kind));
        e.set("goals", Info::of(x.goals));
        e.set("max", Info::of(x.max));
        e.set("mean", Info::of(x.mean));
        res.push_back(e);
    }
    o.set("residuals", Info::listOf(res));
    o.set("line", Info::of(s.line()));
    return o;
}

Info clothResultsInfo(const Document& doc)
{
    Info o = Info::mapOf();
    std::vector<Info> list;
    for (const Object* p : pieceObjects(doc)) {
        Info e = Info::mapOf();
        e.set("piece", Info::of(p->pattern->name));
        if (const Object* r = clothResultOf(doc, p->uuid)) {
            e.set("result_object", Info::of(double(r->id)));
            if (const auto* m = ON_Mesh::Cast(r->geometry.get())) e.set("vertices", Info::of(m->m_V.Count()));
        }
        list.push_back(e);
    }
    o.set("pieces", Info::listOf(list));
    const ClothParams p = clothParams(doc);
    Info params = Info::mapOf();
    params.set("meshDensity", Info::of(p.meshDensity));
    params.set("seamStrength", Info::of(p.seamStrength));
    params.set("stiffness", Info::of(p.stiffness));
    params.set("damping", Info::of(p.damping));
    o.set("params", params);
    return o;
}

}  // namespace dn
