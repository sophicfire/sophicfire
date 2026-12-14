// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Bricks (docs/commands/bricks.md, batch 23): cells, layout, checks, parts and geometry. See Bricks.h.
#include "core/Bricks.h"
#include "SameRandom.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

#include "core/Meshing.h"
#include "core/SurfaceTools.h"
#include "core/Tr.h"
#include "core/Voxel.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn {

// ---------------------------------------------------------------- sizes, colours

BrickDims BrickDims::scaled(double f) const
{
    BrickDims d = *this;
    d.pitch *= f, d.brickH *= f, d.plateH *= f, d.studD *= f, d.studH *= f, d.gap *= f;
    return d;
}

const char* brickModeName(BrickMode m) { return m == BrickMode::Plates ? "Plates" : "Bricks"; }

const std::vector<std::pair<int, int>>& brickSizes()
{
    static const std::vector<std::pair<int, int>> s = {{1, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 6}, {1, 8},
                                                       {2, 2}, {2, 3}, {2, 4}, {2, 6}, {2, 8}};
    return s;
}

bool isBrickSize(int w, int d)
{
    const auto a = std::min(w, d), b = std::max(w, d);
    for (const auto& [s, l] : brickSizes())
        if (s == a && l == b) return true;
    return false;
}

const std::vector<BrickColour>& standardBrickColours()
{
    // Common brick colours by everyday names; the values are this project's own picks of each shade.
    static const std::vector<BrickColour> c = {
        {QT_TRANSLATE_NOOP("DNURBS", "White"), ON_Color(244, 244, 244)},
        {QT_TRANSLATE_NOOP("DNURBS", "Black"), ON_Color(30, 30, 32)},
        {QT_TRANSLATE_NOOP("DNURBS", "Red"), ON_Color(196, 30, 20)},
        {QT_TRANSLATE_NOOP("DNURBS", "Dark Red"), ON_Color(118, 18, 20)},
        {QT_TRANSLATE_NOOP("DNURBS", "Orange"), ON_Color(250, 136, 30)},
        {QT_TRANSLATE_NOOP("DNURBS", "Yellow"), ON_Color(245, 205, 50)},
        {QT_TRANSLATE_NOOP("DNURBS", "Light Yellow"), ON_Color(250, 230, 150)},
        {QT_TRANSLATE_NOOP("DNURBS", "Lime"), ON_Color(185, 225, 30)},
        {QT_TRANSLATE_NOOP("DNURBS", "Green"), ON_Color(40, 125, 65)},
        {QT_TRANSLATE_NOOP("DNURBS", "Dark Green"), ON_Color(25, 72, 50)},
        {QT_TRANSLATE_NOOP("DNURBS", "Sand Green"), ON_Color(160, 188, 172)},
        {QT_TRANSLATE_NOOP("DNURBS", "Azure"), ON_Color(60, 175, 195)},
        {QT_TRANSLATE_NOOP("DNURBS", "Medium Blue"), ON_Color(95, 150, 220)},
        {QT_TRANSLATE_NOOP("DNURBS", "Blue"), ON_Color(10, 85, 190)},
        {QT_TRANSLATE_NOOP("DNURBS", "Dark Blue"), ON_Color(15, 50, 95)},
        {QT_TRANSLATE_NOOP("DNURBS", "Purple"), ON_Color(140, 60, 130)},
        {QT_TRANSLATE_NOOP("DNURBS", "Pink"), ON_Color(250, 155, 175)},
        {QT_TRANSLATE_NOOP("DNURBS", "Tan"), ON_Color(225, 205, 160)},
        {QT_TRANSLATE_NOOP("DNURBS", "Dark Tan"), ON_Color(150, 135, 112)},
        {QT_TRANSLATE_NOOP("DNURBS", "Brown"), ON_Color(95, 55, 38)},
        {QT_TRANSLATE_NOOP("DNURBS", "Light Grey"), ON_Color(160, 165, 170)},
        {QT_TRANSLATE_NOOP("DNURBS", "Dark Grey"), ON_Color(105, 108, 104)},
    };
    return c;
}

namespace {

std::array<double, 3> lab(const ON_Color& c)
{
    auto lin = [](int v) {
        const double s = v / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    const double r = lin(c.Red()), g = lin(c.Green()), b = lin(c.Blue());
    const double X = (0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047;
    const double Y = 0.2126 * r + 0.7152 * g + 0.0722 * b;
    const double Z = (0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883;
    auto f = [](double t) { return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116.0; };
    const double fx = f(X), fy = f(Y), fz = f(Z);
    return {116 * fy - 16, 500 * (fx - fy), 200 * (fy - fz)};
}

}  // namespace

int nearestBrickColour(const std::vector<BrickColour>& palette, const ON_Color& c)
{
    int best = -1;
    double bestD = 0;
    const auto a = lab(c);
    for (size_t i = 0; i < palette.size(); ++i) {
        const auto b = lab(palette[i].colour);
        const double d = (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
        if (best < 0 || d < bestD) best = int(i), bestD = d;
    }
    return best;
}

std::string brickColourShown(const BrickColour& c) { return c.own ? c.name : tr(c.name.c_str()); }

std::string brickHex(const ON_Color& c)
{
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%02x%02x%02x", c.Red(), c.Green(), c.Blue());
    return buf;
}

size_t BrickGrid::filled() const { return size_t(std::count_if(cells.begin(), cells.end(), [](std::int16_t c) { return c >= 0; })); }

// ---------------------------------------------------------------- cells from meshes

BrickGrid bricksFromMeshes(const std::vector<BrickSource>& meshes, const std::vector<BrickColour>& palette, BrickPlacement& place,
                           std::string* why)
{
    auto fail = [&](const std::string& w) {
        if (why) *why = w;
        return BrickGrid{};
    };
    if (palette.empty()) return fail(tr("The palette has no colours."));
    if (!(place.pitch > 0) || !(place.layer > 0)) return fail(tr("The brick size must be more than 0."));
    ON_BoundingBox box;
    for (const auto& s : meshes)
        if (s.mesh && s.mesh->VertexCount()) box.Union(s.mesh->BoundingBox());
    if (!box.IsValid()) return fail(tr("Nothing to fill."));
    const ON_3dVector size = box.Diagonal();
    const double estimate = (size.x / place.pitch + 2) * (size.y / place.pitch + 2) * (size.z / place.layer + 2);
    if (estimate > double(kBrickMaxCells) * 1.2)
        return fail(tr("That is about %1 cells: too many. Use larger bricks (Units) or fewer studs (Studs).", std::to_string(long(estimate))));
    // Cubic cells for the voxel fill: the meshes squashed up and down so a layer is one pitch high.
    const double squash = place.pitch / place.layer;
    ON_Xform to = ON_Xform::DiagonalTransformation(1, 1, squash) * ON_Xform::TranslationTransformation(ON_3dPoint::Origin - box.m_min);
    std::vector<ON_Mesh> moved;
    moved.reserve(meshes.size());
    for (const auto& s : meshes) {
        moved.emplace_back(s.mesh ? *s.mesh : ON_Mesh());
        moved.back().Transform(to);
    }
    std::vector<std::pair<const ON_Mesh*, ON_Color>> in;
    for (size_t i = 0; i < meshes.size(); ++i) in.emplace_back(&moved[i], meshes[i].colour);
    std::string vwhy;
    VoxelGrid v = voxelsFromMeshes(in, place.pitch, &vwhy);
    if (v.empty()) return fail(vwhy.empty() ? tr("Nothing filled: the objects may be too small for one brick, or not closed.") : vwhy);
    int lo[3], hi[3];
    v.bounds(lo, hi);
    BrickGrid g(hi[0] - lo[0] + 1, hi[1] - lo[1] + 1, hi[2] - lo[2] + 1);
    if (g.cells.size() > kBrickMaxCells) return fail(tr("Too many cells. Use larger bricks (Units) or fewer studs (Studs)."));
    place.origin = box.m_min + ON_3dVector(lo[0] * place.pitch, lo[1] * place.pitch, lo[2] * place.layer);
    // Mesh colours snapped once each.
    std::vector<int> snapped(v.palette.size());
    for (size_t i = 0; i < v.palette.size(); ++i) snapped[i] = nearestBrickColour(palette, v.palette[i]);
    for (const auto& [key, ci] : v.cells) {
        int i, j, k;
        VoxelGrid::unkey(key, i, j, k);
        g.set(i - lo[0], j - lo[1], k - lo[2], snapped[ci]);
    }
    // Vertex colours: the cells showing take the nearest coloured vertex's colour (searched in a grid of buckets).
    struct Coloured {
        ON_3dPoint p;
        ON_Color c;
    };
    const double bucket = std::max(place.pitch, place.layer);
    std::unordered_map<std::int64_t, std::vector<Coloured>> buckets;
    auto bkey = [&](int a, int b, int c) {
        return (std::int64_t(a) + (1 << 20)) | ((std::int64_t(b) + (1 << 20)) << 21) | ((std::int64_t(c) + (1 << 20)) << 42);
    };
    for (const auto& s : meshes) {
        if (!s.mesh || s.mesh->m_C.Count() != s.mesh->VertexCount()) continue;
        for (int i = 0; i < s.mesh->VertexCount(); ++i) {
            const ON_3dPoint p = s.mesh->Vertex(i);
            const ON_3dVector q = (p - place.origin) / bucket;
            buckets[bkey(int(std::floor(q.x)), int(std::floor(q.y)), int(std::floor(q.z)))].push_back({p, s.mesh->m_C[i]});
        }
    }
    const int nx = g.nx, ny = g.ny, nz = g.nz;
    std::vector<int> dist(g.cells.size(), -1);
    std::deque<size_t> queue;
    static const int nb[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (int k = 0; k < nz; ++k)
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                if (g.at(i, j, k) < 0) continue;
                bool showing = false;
                for (const auto& d : nb) showing = showing || g.at(i + d[0], j + d[1], k + d[2]) < 0;
                if (!showing) continue;
                const size_t at = g.index(i, j, k);
                dist[at] = 0;
                queue.push_back(at);
                if (buckets.empty()) continue;
                const ON_3dPoint mid = place.origin + ON_3dVector((i + 0.5) * place.pitch, (j + 0.5) * place.pitch, (k + 0.5) * place.layer);
                const ON_3dVector q = (mid - place.origin) / bucket;
                const int bi = int(std::floor(q.x)), bj = int(std::floor(q.y)), bk = int(std::floor(q.z));
                const Coloured* best = nullptr;
                double bestD = 0;
                for (int r = 1; r <= 2 && !best; ++r)
                    for (int a = -r; a <= r; ++a)
                        for (int b = -r; b <= r; ++b)
                            for (int c = -r; c <= r; ++c) {
                                const auto it = buckets.find(bkey(bi + a, bj + b, bk + c));
                                if (it == buckets.end()) continue;
                                for (const auto& v2 : it->second) {
                                    const double d = mid.DistanceTo(v2.p);
                                    if (!best || d < bestD) best = &v2, bestD = d;
                                }
                            }
                if (best) g.set(i, j, k, nearestBrickColour(palette, best->c));
            }
    // Cells inside take the colour of the nearest cell showing (it is never seen; one colour makes larger bricks).
    while (!queue.empty()) {
        const size_t at = queue.front();
        queue.pop_front();
        const int i = int(at % size_t(nx)), j = int((at / size_t(nx)) % size_t(ny)), k = int(at / (size_t(nx) * size_t(ny)));
        for (const auto& d : nb) {
            const int a = i + d[0], b = j + d[1], c = k + d[2];
            if (g.at(a, b, c) < 0) continue;
            const size_t n = g.index(a, b, c);
            if (dist[n] >= 0) continue;
            dist[n] = dist[at] + 1;
            g.cells[n] = g.cells[at];
            queue.push_back(n);
        }
    }
    return g;
}

// ---------------------------------------------------------------- layout

namespace {

struct Layout {
    const BrickGrid& g;
    std::vector<Brick> bricks;
    std::vector<char> alive;
    std::vector<int> owner;  // per cell
    explicit Layout(const BrickGrid& grid) : g(grid), owner(grid.cells.size(), -1) {}

    // Which piece a brick is in: while laying the first time, the bricks laid so far joined as they link (`dsu`); in the
    // improving pass, the pieces of the whole layout before the change (`hint`).
    std::vector<int> dsu;
    const std::vector<int>* hint = nullptr;
    int root(int a)
    {
        while (dsu[size_t(a)] != a) a = dsu[size_t(a)] = dsu[size_t(dsu[size_t(a)])];
        return a;
    }
    int pieceOf(int o)
    {
        if (hint && size_t(o) < hint->size() && (*hint)[size_t(o)] >= 0) return (*hint)[size_t(o)];
        return root(o);
    }
    // How many different pieces the bricks under and over a footprint are in.
    int piecesTouched(int x, int y, int z, int w, int d)
    {
        int found[32];
        int n = 0;
        for (int dz : {-1, 1}) {
            const int k = z + dz;
            if (k < 0 || k >= g.nz) continue;
            for (int j = y; j < y + d; ++j)
                for (int i = x; i < x + w; ++i) {
                    const int o = owner[g.index(i, j, k)];
                    if (o < 0) continue;
                    const int p = pieceOf(o);
                    bool seen = false;
                    for (int q = 0; q < n; ++q) seen = seen || found[q] == p;
                    if (!seen && n < 32) found[n++] = p;
                }
        }
        return n;
    }
    int add(const Brick& b)
    {
        const int id = int(bricks.size());
        bricks.push_back(b);
        alive.push_back(1);
        dsu.push_back(id);
        for (int j = b.y; j < b.y + b.d; ++j)
            for (int i = b.x; i < b.x + b.w; ++i) owner[g.index(i, j, b.z)] = id;
        for (int dz : {-1, 1}) {
            const int k = b.z + dz;
            if (k < 0 || k >= g.nz) continue;
            for (int j = b.y; j < b.y + b.d; ++j)
                for (int i = b.x; i < b.x + b.w; ++i)
                    if (const int o = owner[g.index(i, j, k)]; o >= 0) dsu[size_t(root(o))] = root(id);
        }
        return id;
    }
    void remove(int id)
    {
        const Brick& b = bricks[size_t(id)];
        alive[size_t(id)] = 0;
        for (int j = b.y; j < b.y + b.d; ++j)
            for (int i = b.x; i < b.x + b.w; ++i) owner[g.index(i, j, b.z)] = -1;
    }
    void restore(int id)
    {
        const Brick& b = bricks[size_t(id)];
        alive[size_t(id)] = 1;
        for (int j = b.y; j < b.y + b.d; ++j)
            for (int i = b.x; i < b.x + b.w; ++i) owner[g.index(i, j, b.z)] = id;
    }
    // The distinct bricks under (dz -1) or over (+1) a footprint, and whether it is one brick of exactly this footprint.
    int linksAt(int x, int y, int z, int w, int d, int dz, bool& same) const
    {
        same = false;
        const int k = z + dz;
        if (k < 0 || k >= g.nz) return 0;
        int found[16];
        int n = 0;
        bool overflow = false;
        for (int j = y; j < y + d; ++j)
            for (int i = x; i < x + w; ++i) {
                const int o = owner[g.index(i, j, k)];
                if (o < 0) continue;
                bool seen = false;
                for (int q = 0; q < n; ++q) seen = seen || found[q] == o;
                if (!seen) {
                    if (n < 16) found[n++] = o;
                    else overflow = true;
                }
            }
        if (n == 1) {
            const Brick& b = bricks[size_t(found[0])];
            same = b.x == x && b.y == y && b.w == w && b.d == d;
        }
        return overflow ? 16 : n;
    }
    bool fits(int x, int y, int z, int w, int d, int colour) const
    {
        if (x + w > g.nx || y + d > g.ny) return false;
        for (int j = y; j < y + d; ++j)
            for (int i = x; i < x + w; ++i) {
                const size_t at = g.index(i, j, z);
                if (g.cells[at] != colour || owner[at] >= 0) return false;
            }
        return true;
    }
    // Covers the cells of layer z in `cells` (indices into the layer, in scan order) that have no brick yet: at each one
    // the brick with the best score that has it as its lowest corner. `noise` > 0 adds randomness (the improving pass).
    bool loose(int i, int j, int z) const { return g.at(i, j, z - 1) < 0 && g.at(i, j, z + 1) < 0; }
    // How good a brick at (x, y, z), w x d is (it fits).
    double score(int x, int y, int z, int w, int d, bool stagger)
    {
        double score = 10.0 * w * d;
        if (!stagger) return score + (w >= d ? 1 : 0);
        bool sameBelow = false, sameAbove = false;
        const int below = linksAt(x, y, z, w, d, -1, sameBelow);
        const int above = linksAt(x, y, z, w, d, +1, sameAbove);
        // Links count for more than a little size, and a brick right on top of one of the same size (a joint carried
        // straight up) counts against.
        score += 12.0 * (below + above);
        if (sameBelow) score -= 40;
        if (sameAbove) score -= 40;
        if (w != d && (w > d) == (z % 2 == 0)) score += 2;
        // Cells with nothing above or below hold on only sideways: a brick joining them to cells that are held up or
        // down counts for a lot.
        int n = 0;
        for (int j = y; j < y + d; ++j)
            for (int i = x; i < x + w; ++i) n += loose(i, j, z) ? 1 : 0;
        if (n > 0 && n < w * d) score += 30.0 * n;
        // Joining pieces that are still apart counts for most of all.
        const int pieces = piecesTouched(x, y, z, w, d);
        if (pieces > 1) score += 60.0 * (pieces - 1);
        return score;
    }
    // Covers the cells of layer z in `cells` (indices into the layer, in scan order) that have no brick yet. First each
    // loose cell (nothing above or below) gets the best brick reaching it from a cell that is held (any placement over
    // it); then, in scan order, each cell left gets the best brick that has it as its lowest corner. `noise` > 0 adds
    // randomness (the improving pass).
    void fill(int z, const std::vector<int>& cells, bool stagger, std::mt19937* rng, double noise, std::vector<int>* made)
    {
        dn::UniformReal jitter(0, noise > 0 ? noise : 1);
        auto place = [&](int x, int y, int w, int d, int colour) {
            Brick b;
            b.x = x, b.y = y, b.z = z, b.w = w, b.d = d, b.colour = colour;
            const int id = add(b);
            if (made) made->push_back(id);
        };
        if (stagger)
            for (int c : cells) {
                const int cx = c % g.nx, cy = c / g.nx;
                const size_t at = g.index(cx, cy, z);
                if (g.cells[at] < 0 || owner[at] >= 0 || !loose(cx, cy, z)) continue;
                const int colour = g.cells[at];
                double best = -1e18;
                int bx = 0, by = 0, bw = 0, bd = 0;
                for (const auto& [s, l] : brickSizes())
                    for (int turn = 0; turn < (s == l ? 1 : 2); ++turn) {
                        const int w = turn ? l : s, d = turn ? s : l;
                        for (int oy = 0; oy < d; ++oy)
                            for (int ox = 0; ox < w; ++ox) {
                                const int x = cx - ox, y = cy - oy;
                                if (x < 0 || y < 0 || !fits(x, y, z, w, d, colour)) continue;
                                bool held = false;
                                for (int j = y; j < y + d && !held; ++j)
                                    for (int i = x; i < x + w && !held; ++i) held = !loose(i, j, z);
                                if (!held) continue;
                                double sc = score(x, y, z, w, d, true);
                                if (rng && noise > 0) sc += jitter(*rng);
                                if (sc > best) best = sc, bx = x, by = y, bw = w, bd = d;
                            }
                    }
                if (bw) place(bx, by, bw, bd, colour);
            }
        for (int c : cells) {
            const int x = c % g.nx, y = c / g.nx;
            const size_t at = g.index(x, y, z);
            if (g.cells[at] < 0 || owner[at] >= 0) continue;
            const int colour = g.cells[at];
            double bestScore = -1e18;
            int bw = 1, bd = 1;
            for (const auto& [s, l] : brickSizes())
                for (int turn = 0; turn < (s == l ? 1 : 2); ++turn) {
                    const int w = turn ? l : s, d = turn ? s : l;
                    if (!fits(x, y, z, w, d, colour)) continue;
                    double sc = score(x, y, z, w, d, stagger);
                    if (rng && noise > 0) sc += jitter(*rng);
                    if (sc > bestScore) bestScore = sc, bw = w, bd = d;
                }
            place(x, y, bw, bd, colour);
        }
    }
};

// Links between bricks (lower, upper), each pair once.
std::vector<std::pair<int, int>> linksOf(const BrickGrid& g, const std::vector<Brick>& bricks, const std::vector<char>& alive,
                                         const std::vector<int>& owner)
{
    std::vector<std::pair<int, int>> links;
    std::vector<int> seen;
    for (size_t b = 0; b < bricks.size(); ++b) {
        if (!alive[b]) continue;
        const Brick& r = bricks[b];
        if (r.z + 1 >= g.nz) continue;
        seen.clear();
        for (int j = r.y; j < r.y + r.d; ++j)
            for (int i = r.x; i < r.x + r.w; ++i) {
                const int o = owner[g.index(i, j, r.z + 1)];
                if (o >= 0 && std::find(seen.begin(), seen.end(), o) == seen.end()) seen.push_back(o);
            }
        for (int o : seen) links.emplace_back(int(b), o);
    }
    return links;
}

BrickStability stabilityOf(const BrickGrid& g, const std::vector<Brick>& bricks, const std::vector<char>& alive,
                           const std::vector<int>& owner)
{
    BrickStability s;
    const auto links = linksOf(g, bricks, alive, owner);
    s.links = links.size();
    const size_t n = bricks.size();
    // Pieces.
    std::vector<int> parent(n);
    for (size_t i = 0; i < n; ++i) parent[i] = int(i);
    auto find = [&](int a) {
        while (parent[size_t(a)] != a) a = parent[size_t(a)] = parent[size_t(parent[size_t(a)])];
        return a;
    };
    for (const auto& [a, b] : links) parent[size_t(find(a))] = find(b);
    std::map<int, std::pair<int, bool>> pieces;  // root -> (bricks, on the bottom layer)
    for (size_t i = 0; i < n; ++i) {
        if (!alive[i]) continue;
        auto& p = pieces[find(int(i))];
        ++p.first;
        p.second = p.second || bricks[i].z == 0;
    }
    s.parts = int(pieces.size());
    std::vector<std::pair<int, int>> order;  // (-size, root)
    for (const auto& [root, p] : pieces) {
        order.emplace_back(-p.first, root);
        if (!p.second) ++s.floating;
    }
    std::sort(order.begin(), order.end());
    std::map<int, int> partIndex;
    for (size_t i = 0; i < order.size(); ++i) partIndex[order[i].second] = int(i);
    s.partOf.assign(n, -1);
    for (size_t i = 0; i < n; ++i) {
        if (!alive[i]) continue;
        const int root = find(int(i));
        s.partOf[i] = partIndex[root];
        if (!pieces[root].second) s.floatingBricks.push_back(int(i));
    }
    // Weak links: the bridges of the link graph (iterative depth-first search, low-link numbers).
    std::vector<std::vector<std::pair<int, int>>> adj(n);  // (other, link index)
    for (size_t e = 0; e < links.size(); ++e) {
        adj[size_t(links[e].first)].emplace_back(links[e].second, int(e));
        adj[size_t(links[e].second)].emplace_back(links[e].first, int(e));
    }
    std::vector<int> tin(n, -1), low(n, 0);
    int timer = 0;
    struct Frame {
        int v, viaEdge;
        size_t next;
    };
    std::vector<Frame> stack;
    for (size_t root = 0; root < n; ++root) {
        if (!alive[root] || tin[root] >= 0) continue;
        stack.push_back({int(root), -1, 0});
        tin[root] = low[root] = timer++;
        while (!stack.empty()) {
            Frame& f = stack.back();
            const size_t v = size_t(f.v);
            if (f.next < adj[v].size()) {
                const auto [to, e] = adj[v][f.next++];
                if (e == f.viaEdge) continue;
                if (tin[size_t(to)] >= 0) {
                    low[v] = std::min(low[v], tin[size_t(to)]);
                } else {
                    tin[size_t(to)] = low[size_t(to)] = timer++;
                    stack.push_back({to, e, 0});
                }
                continue;
            }
            const int via = f.viaEdge;
            stack.pop_back();
            if (!stack.empty()) {
                const size_t p = size_t(stack.back().v);
                low[p] = std::min(low[p], low[v]);
                if (low[v] > tin[p]) s.weakLinks.push_back(links[size_t(via)]);
            }
        }
    }
    s.weak = int(s.weakLinks.size());
    return s;
}

}  // namespace

double brickLayoutCost(const BrickStability& s, size_t bricks)
{
    return 1000.0 * std::max(0, s.parts - 1) + 300.0 * s.floating + 20.0 * s.weak + 1.0 * double(bricks) - 2.0 * double(s.links);
}

std::vector<Brick> layoutBricks(const BrickGrid& g, const BrickLayoutSettings& s)
{
    Layout L(g);
    const int layerCells = g.nx * g.ny;
    std::vector<int> all(size_t(std::max(0, layerCells)));
    for (int c = 0; c < layerCells; ++c) all[size_t(c)] = c;
    // Greedy, layer by layer from the bottom.
    for (int z = 0; z < g.nz; ++z) L.fill(z, all, s.stagger, nullptr, 0, nullptr);
    if (s.iterations > 0 && s.stagger && !L.bricks.empty()) {
        std::mt19937 rng(s.seed);
        BrickStability st = stabilityOf(g, L.bricks, L.alive, L.owner);
        size_t count = L.bricks.size();
        double cost = brickLayoutCost(st, count);
        std::vector<int> region, removed, made;
        for (int it = 0; it < s.iterations; ++it) {
            if (s.progress && it % 50 == 0 && !s.progress(double(it) / s.iterations)) break;
            // A brick to start from: one in a weak spot or a separate piece (more often), else any.
            int seed = -1;
            dn::UniformReal coin(0, 1);
            if ((st.weak > 0 || st.parts > 1) && coin(rng) < 0.7) {
                std::vector<int> pick;
                for (const auto& [a, b] : st.weakLinks) pick.push_back(a), pick.push_back(b);
                for (size_t i = 0; i < st.partOf.size(); ++i)
                    if (st.partOf[i] > 0) pick.push_back(int(i));
                if (!pick.empty()) seed = pick[dn::UniformInt(0, pick.size() - 1)(rng)];
            }
            if (seed < 0 || !L.alive[size_t(seed)]) {
                for (int tries = 0; tries < 20 && (seed < 0 || !L.alive[size_t(seed)]); ++tries)
                    seed = int(dn::UniformInt(0, L.bricks.size() - 1)(rng));
                if (!L.alive[size_t(seed)]) continue;
            }
            const Brick sb = L.bricks[size_t(seed)];
            // The area round it re-laid: the bricks of its layer reaching into it.
            const int r = dn::UniformInt(1, 3)(rng);
            const int x0 = std::max(0, sb.x - r), x1 = std::min(g.nx - 1, sb.x + sb.w - 1 + r);
            const int y0 = std::max(0, sb.y - r), y1 = std::min(g.ny - 1, sb.y + sb.d - 1 + r);
            removed.clear();
            for (int j = y0; j <= y1; ++j)
                for (int i = x0; i <= x1; ++i) {
                    const int o = L.owner[g.index(i, j, sb.z)];
                    if (o >= 0 && std::find(removed.begin(), removed.end(), o) == removed.end()) removed.push_back(o);
                }
            region.clear();
            for (int o : removed) {
                const Brick& b = L.bricks[size_t(o)];
                for (int j = b.y; j < b.y + b.d; ++j)
                    for (int i = b.x; i < b.x + b.w; ++i) region.push_back(j * g.nx + i);
                L.remove(o);
            }
            std::sort(region.begin(), region.end());
            made.clear();
            L.hint = &st.partOf;
            L.fill(sb.z, region, true, &rng, 14, &made);
            L.hint = nullptr;
            const size_t newCount = count - removed.size() + made.size();
            BrickStability ns = stabilityOf(g, L.bricks, L.alive, L.owner);
            const double nc = brickLayoutCost(ns, newCount);
            if (nc <= cost) {
                cost = nc, st = std::move(ns), count = newCount;
            } else {
                for (int m : made) L.remove(m);
                for (int o : removed) L.restore(o);
            }
            // Keep the brick list from growing without end: drop the dead ones now and then.
            if (L.bricks.size() > 4 * count + 64) {
                Layout C(g);
                for (size_t i = 0; i < L.bricks.size(); ++i)
                    if (L.alive[i]) C.add(L.bricks[i]);
                L.bricks = std::move(C.bricks), L.alive = std::move(C.alive), L.owner = std::move(C.owner), L.dsu = std::move(C.dsu);
                st = stabilityOf(g, L.bricks, L.alive, L.owner);
            }
        }
    }
    std::vector<Brick> out;
    for (size_t i = 0; i < L.bricks.size(); ++i)
        if (L.alive[i]) out.push_back(L.bricks[i]);
    std::sort(out.begin(), out.end(), [](const Brick& a, const Brick& b) { return std::tie(a.z, a.y, a.x) < std::tie(b.z, b.y, b.x); });
    return out;
}

std::string checkLayout(const BrickGrid& g, const std::vector<Brick>& bricks)
{
    std::vector<int> owner(g.cells.size(), -1);
    for (size_t n = 0; n < bricks.size(); ++n) {
        const Brick& b = bricks[n];
        if (!isBrickSize(b.w, b.d)) return "brick " + std::to_string(n) + " is not a standard size";
        if (b.x < 0 || b.y < 0 || b.z < 0 || b.x + b.w > g.nx || b.y + b.d > g.ny || b.z >= g.nz)
            return "brick " + std::to_string(n) + " is outside the grid";
        for (int j = b.y; j < b.y + b.d; ++j)
            for (int i = b.x; i < b.x + b.w; ++i) {
                const size_t at = g.index(i, j, b.z);
                if (g.cells[at] < 0) return "brick " + std::to_string(n) + " covers an empty cell";
                if (g.cells[at] != b.colour) return "brick " + std::to_string(n) + " covers a cell of another colour";
                if (owner[at] >= 0) return "bricks " + std::to_string(owner[at]) + " and " + std::to_string(n) + " overlap";
                owner[at] = int(n);
            }
    }
    for (size_t at = 0; at < g.cells.size(); ++at)
        if (g.cells[at] >= 0 && owner[at] < 0) return "cell " + std::to_string(at) + " is not covered";
    return {};
}

BrickStability brickStability(const BrickGrid& g, const std::vector<Brick>& bricks)
{
    std::vector<int> owner(g.cells.size(), -1);
    for (size_t n = 0; n < bricks.size(); ++n) {
        const Brick& b = bricks[n];
        for (int j = b.y; j < b.y + b.d; ++j)
            for (int i = b.x; i < b.x + b.w; ++i)
                if (g.inside(i, j, b.z)) owner[g.index(i, j, b.z)] = int(n);
    }
    return stabilityOf(g, bricks, std::vector<char>(bricks.size(), 1), owner);
}

// ---------------------------------------------------------------- parts

namespace {
void sortParts(std::vector<BrickPart>& p)
{
    std::sort(p.begin(), p.end(), [](const BrickPart& a, const BrickPart& b) {
        if (a.plate != b.plate) return !a.plate;
        if (a.w * a.d != b.w * b.d) return a.w * a.d > b.w * b.d;
        if (a.w != b.w) return a.w > b.w;
        return a.colour < b.colour;
    });
}
}  // namespace

std::vector<BrickPart> countParts(const std::vector<Brick>& bricks, const std::vector<BrickColour>& palette, bool plates)
{
    std::vector<BrickPart> out;
    for (const Brick& b : bricks) {
        BrickPart p;
        p.w = std::min(b.w, b.d), p.d = std::max(b.w, b.d), p.plate = plates;
        if (b.colour >= 0 && size_t(b.colour) < palette.size()) p.colour = palette[size_t(b.colour)].name, p.rgb = palette[size_t(b.colour)].colour;
        p.count = 1;
        addParts(out, {p});
    }
    return out;
}

void addParts(std::vector<BrickPart>& into, const std::vector<BrickPart>& more)
{
    for (const BrickPart& p : more) {
        auto it = std::find_if(into.begin(), into.end(), [&](const BrickPart& q) {
            return q.w == p.w && q.d == p.d && q.plate == p.plate && q.colour == p.colour && q.rgb == p.rgb;
        });
        if (it != into.end()) it->count += p.count;
        else into.push_back(p);
    }
    sortParts(into);
}

std::string partsCsv(const std::vector<BrickPart>& parts)
{
    auto quoted = [](const std::string& s) {
        if (s.find_first_of(",\"\n") == std::string::npos) return s;
        std::string q = "\"";
        for (char c : s) q += c == '"' ? std::string("\"\"") : std::string(1, c);
        return q + "\"";
    };
    std::string out = "Count,Size,Kind,Color,Hex\n";
    for (const BrickPart& p : parts)
        out += std::to_string(p.count) + "," + std::to_string(p.w) + "x" + std::to_string(p.d) + "," + (p.plate ? "Plate" : "Brick") +
               "," + quoted(p.colour) + "," + brickHex(p.rgb) + "\n";
    return out;
}

std::string encodeParts(const std::vector<BrickPart>& parts)
{
    std::string out;
    for (const BrickPart& p : parts) {
        if (!out.empty()) out += ";";
        std::string name = p.colour;
        std::replace(name.begin(), name.end(), ' ', '_');
        std::replace(name.begin(), name.end(), ';', ',');
        out += std::to_string(p.w) + "x" + std::to_string(p.d) + " " + (p.plate ? "Plate" : "Brick") + " " + name + " " + brickHex(p.rgb) +
               " " + std::to_string(p.count);
    }
    return out;
}

std::vector<BrickPart> decodeParts(const std::string& text)
{
    std::vector<BrickPart> out;
    std::stringstream all(text);
    for (std::string item; std::getline(all, item, ';');) {
        std::istringstream in(item);
        std::string size, kind, name, hex;
        int count = 0;
        if (!(in >> size >> kind >> name >> hex >> count) || count <= 0) continue;
        BrickPart p;
        if (std::sscanf(size.c_str(), "%dx%d", &p.w, &p.d) != 2) continue;
        p.plate = kind == "Plate";
        std::replace(name.begin(), name.end(), '_', ' ');
        p.colour = name;
        unsigned v = 0;
        if (hex.size() == 7 && hex[0] == '#' && std::sscanf(hex.c_str() + 1, "%x", &v) == 1)
            p.rgb = ON_Color(int((v >> 16) & 0xff), int((v >> 8) & 0xff), int(v & 0xff));
        p.count = count;
        addParts(out, {p});
    }
    return out;
}

// ---------------------------------------------------------------- geometry

ON_3dPoint brickCorner(const Brick& b, const BrickPlacement& place)
{
    return place.origin + ON_3dVector(b.x * place.pitch, b.y * place.pitch, b.z * place.layer);
}

namespace {

ON_Brep* planarFace(const std::vector<ON_3dPoint>& corners, const std::vector<ON_Circle>& holes)
{
    ON_Plane plane(corners[0], corners[1], corners[2]);
    ON_SimpleArray<ON_Curve*> outer;
    for (size_t i = 0; i < corners.size(); ++i) outer.Append(new ON_LineCurve(corners[i], corners[(i + 1) % corners.size()]));
    ON_Brep* b = ON_BrepTrimmedPlane(plane, outer, false);
    if (!b) {
        for (int i = 0; i < outer.Count(); ++i) delete outer[i];
        return nullptr;
    }
    for (const ON_Circle& c : holes) {
        ON_SimpleArray<ON_Curve*> loop;
        auto* arc = new ON_ArcCurve(c);
        arc->Reverse();  // inner loops run the other way round
        loop.Append(arc);
        b->NewPlanarFaceLoop(0, ON_BrepLoop::inner, loop, false);
    }
    return b;
}

// A brick at the origin (its lowest cell's corner).
std::unique_ptr<ON_Brep> makeBrick(int w, int d, bool plate, const BrickDims& dims)
{
    const double g = dims.gap / 2, h = plate ? dims.plateH : dims.brickH;
    const double x0 = g, y0 = g, x1 = w * dims.pitch - g, y1 = d * dims.pitch - g;
    const ON_3dPoint a(x0, y0, 0), b(x1, y0, 0), c(x1, y1, 0), e(x0, y1, 0);
    const ON_3dPoint A(x0, y0, h), B(x1, y0, h), C(x1, y1, h), E(x0, y1, h);
    std::vector<ON_Circle> holes;
    for (int j = 0; j < d; ++j)
        for (int i = 0; i < w; ++i) {
            ON_Plane p = ON_Plane::World_xy;
            p.origin = ON_3dPoint((i + 0.5) * dims.pitch, (j + 0.5) * dims.pitch, h);
            p.UpdateEquation();
            holes.emplace_back(p, dims.studD / 2);
        }
    std::vector<std::unique_ptr<ON_Brep>> pieces;
    auto put = [&](ON_Brep* p) {
        if (p) pieces.emplace_back(p);
    };
    put(planarFace({a, e, c, b}, {}));
    put(planarFace({A, B, C, E}, holes));
    put(planarFace({a, b, B, A}, {}));
    put(planarFace({b, c, C, B}, {}));
    put(planarFace({c, e, E, C}, {}));
    put(planarFace({e, a, A, E}, {}));
    for (const ON_Circle& hole : holes) put(ON_BrepCylinder(ON_Cylinder(hole, dims.studH), false, true));
    std::vector<const ON_Brep*> in;
    for (const auto& p : pieces) in.push_back(p.get());
    const double tol = std::max(1e-6, dims.pitch * 1e-5);
    JoinBrepsResult joined = joinBreps(in, tol);
    if (joined.breps.size() == 1) return std::move(joined.breps[0]);
    // Could not join into one (should not happen): the pieces in one brep, as they are.
    auto all = std::make_unique<ON_Brep>();
    for (const auto& p : pieces) all->Append(*p);
    return all;
}

}  // namespace

std::unique_ptr<ON_Brep> brickSolid(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at)
{
    static std::mutex lock;
    static std::map<std::tuple<int, int, bool, double, double, double, double, double, double>, std::shared_ptr<const ON_Brep>> made;
    std::shared_ptr<const ON_Brep> proto;
    {
        const std::lock_guard<std::mutex> hold(lock);
        auto& slot = made[{w, d, plate, dims.pitch, dims.brickH, dims.plateH, dims.studD, dims.studH, dims.gap}];
        if (!slot) slot = makeBrick(w, d, plate, dims);
        proto = slot;
    }
    auto b = std::make_unique<ON_Brep>(*proto);
    b->Translate(at - ON_3dPoint::Origin);
    return b;
}

namespace {

// A brick's faces as quads (triangles repeat their last corner), each with its outward normal, at the origin.
void brickFaces(int w, int d, double h, const BrickDims& dims, int sides,
                const std::function<void(const std::array<ON_3dPoint, 4>&, const ON_3dVector&)>& face)
{
    const double g = dims.gap / 2;
    const double x0 = g, y0 = g, x1 = w * dims.pitch - g, y1 = d * dims.pitch - g;
    face({ON_3dPoint(x0, y0, 0), ON_3dPoint(x0, y1, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x1, y0, 0)}, -ON_3dVector::ZAxis);
    face({ON_3dPoint(x0, y0, h), ON_3dPoint(x1, y0, h), ON_3dPoint(x1, y1, h), ON_3dPoint(x0, y1, h)}, ON_3dVector::ZAxis);
    face({ON_3dPoint(x0, y0, 0), ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y0, h), ON_3dPoint(x0, y0, h)}, -ON_3dVector::YAxis);
    face({ON_3dPoint(x1, y0, 0), ON_3dPoint(x1, y1, 0), ON_3dPoint(x1, y1, h), ON_3dPoint(x1, y0, h)}, ON_3dVector::XAxis);
    face({ON_3dPoint(x1, y1, 0), ON_3dPoint(x0, y1, 0), ON_3dPoint(x0, y1, h), ON_3dPoint(x1, y1, h)}, ON_3dVector::YAxis);
    face({ON_3dPoint(x0, y1, 0), ON_3dPoint(x0, y0, 0), ON_3dPoint(x0, y0, h), ON_3dPoint(x0, y1, h)}, -ON_3dVector::XAxis);
    if (sides < 3) return;
    const double r = dims.studD / 2, top = h + dims.studH;
    for (int j = 0; j < d; ++j)
        for (int i = 0; i < w; ++i) {
            const double cx = (i + 0.5) * dims.pitch, cy = (j + 0.5) * dims.pitch;
            for (int s = 0; s < sides; ++s) {
                const double a0 = 2 * ON_PI * s / sides, a1 = 2 * ON_PI * (s + 1) / sides, am = (a0 + a1) / 2;
                const ON_3dPoint p0(cx + r * std::cos(a0), cy + r * std::sin(a0), h), p1(cx + r * std::cos(a1), cy + r * std::sin(a1), h);
                const ON_3dPoint q0(p0.x, p0.y, top), q1(p1.x, p1.y, top);
                face({p0, p1, q1, q0}, ON_3dVector(std::cos(am), std::sin(am), 0));
                face({ON_3dPoint(cx, cy, top), q0, q1, q1}, ON_3dVector::ZAxis);
            }
        }
}

}  // namespace

ON_Mesh brickMesh(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at, int studSides)
{
    ON_Mesh m;
    const ON_3dVector off = at - ON_3dPoint::Origin;
    brickFaces(w, d, plate ? dims.plateH : dims.brickH, dims, studSides, [&](const std::array<ON_3dPoint, 4>& q, const ON_3dVector&) {
        const int base = m.VertexCount();
        const bool tri = q[2] == q[3];
        for (int c = 0; c < (tri ? 3 : 4); ++c) m.SetVertex(base + c, q[size_t(c)] + off);
        if (tri) m.SetTriangle(m.FaceCount(), base, base + 1, base + 2);
        else m.SetQuad(m.FaceCount(), base, base + 1, base + 2, base + 3);
    });
    m.ComputeVertexNormals();
    return m;
}

std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> brickPreviewMeshes(
    const std::vector<Brick>& bricks, const std::vector<BrickColour>& palette, const BrickDims& dims, const BrickPlacement& place,
    bool plates)
{
    std::map<int, std::shared_ptr<DisplayMesh>> byColour;
    const int sides = bricks.size() > 20000 ? 0 : bricks.size() > 4000 ? 4 : 8;  // big models: plainer studs, or none
    for (const Brick& b : bricks) {
        auto& m = byColour[b.colour];
        if (!m) m = std::make_shared<DisplayMesh>();
        const ON_3dVector off = brickCorner(b, place) - ON_3dPoint::Origin;
        brickFaces(b.w, b.d, plates ? dims.plateH : dims.brickH, dims, sides, [&](const std::array<ON_3dPoint, 4>& q, const ON_3dVector& n) {
            const int base = int(m->vertices.size());
            for (const ON_3dPoint& p : q) m->vertices.push_back(p + off), m->normals.push_back(n);
            const bool tri = q[2] == q[3];
            m->faces.push_back({base, base + 1, base + 2, tri ? base + 2 : base + 3});
        });
    }
    std::vector<std::pair<ON_Color, std::shared_ptr<const DisplayMesh>>> out;
    for (auto& [c, m] : byColour)
        out.emplace_back(c >= 0 && size_t(c) < palette.size() ? palette[size_t(c)].colour : ON_Color(200, 200, 200), m);
    return out;
}

std::shared_ptr<const DisplayMesh> brickDisplayMesh(int w, int d, bool plate, const BrickDims& dims, const ON_3dPoint& at)
{
    auto m = std::make_shared<DisplayMesh>();
    const ON_3dVector off = at - ON_3dPoint::Origin;
    brickFaces(w, d, plate ? dims.plateH : dims.brickH, dims, 16, [&](const std::array<ON_3dPoint, 4>& q, const ON_3dVector& n) {
        const int base = int(m->vertices.size());
        for (const ON_3dPoint& p : q) m->vertices.push_back(p + off), m->normals.push_back(n);
        m->faces.push_back({base, base + 1, base + 2, q[2] == q[3] ? base + 2 : base + 3});
    });
    return m;
}

}  // namespace dn
