// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39Y: a mesh's skeleton, sections, mirror plane and upward level (see MeshSkeleton.h).
#include "core/MeshSkeleton.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdlib>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <unordered_map>

#include "core/ClippingSection.h"
#include "core/VoxelField.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4g", std::abs(v) < 1e-9 ? 0.0 : v);
    return b;
}
std::string pt(const ON_3dPoint& p) { return "(" + num(p.x) + ", " + num(p.y) + ", " + num(p.z) + ")"; }

// ---------------------------------------------------------------- voxels

struct Vox {
    size_t nx = 0, ny = 0, nz = 0;
    ON_3dPoint origin;  // centre of voxel (0, 0, 0)
    double h = 1;
    std::vector<char> v;
    size_t at(size_t i, size_t j, size_t k) const { return (k * ny + j) * nx + i; }
    ON_3dPoint centre(size_t id) const
    {
        const size_t i = id % nx, j = (id / nx) % ny, k = id / (nx * ny);
        return origin + ON_3dVector(double(i) * h, double(j) * h, double(k) * h);
    }
};

// The 3 x 3 x 3 neighbourhood, positions 0..26 (dx + 1) + 3 (dy + 1) + 9 (dz + 1), centre 13.
struct Neighbourhood {
    std::array<std::vector<int>, 27> adj26, adj6;
    std::array<int, 27> manhattan{};
    Neighbourhood()
    {
        for (int p = 0; p < 27; ++p) {
            const int x = p % 3 - 1, y = (p / 3) % 3 - 1, z = p / 9 - 1;
            manhattan[size_t(p)] = std::abs(x) + std::abs(y) + std::abs(z);
            for (int q = 0; q < 27; ++q) {
                if (q == p) continue;
                const int X = q % 3 - 1, Y = (q / 3) % 3 - 1, Z = q / 9 - 1;
                const int dx = std::abs(X - x), dy = std::abs(Y - y), dz = std::abs(Z - z);
                if (std::max({dx, dy, dz}) == 1) adj26[size_t(p)].push_back(q);
                if (dx + dy + dz == 1) adj6[size_t(p)].push_back(q);
            }
        }
    }
};
const Neighbourhood& nbh()
{
    static const Neighbourhood n;
    return n;
}

// Removing the centre changes no connection: the solid's neighbours (26) are one piece, and the empty 18-neighbours
// 6-connected to the centre are one piece.
bool simple(const std::array<char, 27>& o)
{
    const Neighbourhood& N = nbh();
    // Object: 26-components among the 26 neighbours.
    int comps = 0;
    std::array<char, 27> seen{};
    int stack[27];
    for (int p = 0; p < 27; ++p) {
        if (p == 13 || !o[size_t(p)] || seen[size_t(p)]) continue;
        if (++comps > 1) return false;
        int sp = 0;
        stack[sp++] = p;
        seen[size_t(p)] = 1;
        while (sp) {
            const int c = stack[--sp];
            for (int q : N.adj26[size_t(c)])
                if (q != 13 && o[size_t(q)] && !seen[size_t(q)]) seen[size_t(q)] = 1, stack[sp++] = q;
        }
    }
    if (comps != 1) return false;
    // Background: 6-components within the 18-neighbourhood that touch a face neighbour.
    seen.fill(0);
    comps = 0;
    for (int p = 0; p < 27; ++p) {
        if (N.manhattan[size_t(p)] != 1 || o[size_t(p)] || seen[size_t(p)]) continue;
        if (++comps > 1) return false;
        int sp = 0;
        stack[sp++] = p;
        seen[size_t(p)] = 1;
        while (sp) {
            const int c = stack[--sp];
            for (int q : N.adj6[size_t(c)])
                if (q != 13 && N.manhattan[size_t(q)] <= 2 && !o[size_t(q)] && !seen[size_t(q)]) seen[size_t(q)] = 1, stack[sp++] = q;
        }
    }
    return comps == 1;
}

// ---------------------------------------------------------------- 2-D helpers for loops in a plane

struct Loop2 {
    std::vector<ON_2dPoint> p;  // closed: last != first
};

double signedArea(const Loop2& l)
{
    double a = 0;
    for (size_t i = 0; i < l.p.size(); ++i) {
        const ON_2dPoint& p = l.p[i];
        const ON_2dPoint& q = l.p[(i + 1) % l.p.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

bool inside(const Loop2& l, const ON_2dPoint& x)
{
    bool in = false;
    for (size_t i = 0, j = l.p.size() - 1; i < l.p.size(); j = i++) {
        const ON_2dPoint &a = l.p[i], &b = l.p[j];
        if ((a.y > x.y) != (b.y > x.y) && x.x < (b.x - a.x) * (x.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

// Main directions of a loop (its outline weighted by length): extents along them.
void extents(const Loop2& l, double& w, double& t, ON_2dVector& wdir, ON_2dPoint& mid)
{
    double sx = 0, sy = 0, sl = 0;
    for (size_t i = 0; i < l.p.size(); ++i) {
        const ON_2dPoint &a = l.p[i], &b = l.p[(i + 1) % l.p.size()];
        const double len = a.DistanceTo(b);
        sx += len * 0.5 * (a.x + b.x), sy += len * 0.5 * (a.y + b.y), sl += len;
    }
    mid = sl > 0 ? ON_2dPoint(sx / sl, sy / sl) : l.p[0];
    double cxx = 0, cyy = 0, cxy = 0;
    for (size_t i = 0; i < l.p.size(); ++i) {
        const ON_2dPoint &a = l.p[i], &b = l.p[(i + 1) % l.p.size()];
        const double len = a.DistanceTo(b);
        const double x = 0.5 * (a.x + b.x) - mid.x, y = 0.5 * (a.y + b.y) - mid.y;
        cxx += len * x * x, cyy += len * y * y, cxy += len * x * y;
    }
    // The main direction, then (card 39Y round 2) the turn within +-45 degrees of it whose box is smallest: a square
    // section's main direction is any, and along its diagonal it read 1.41 times too wide.
    const double ang0 = 0.5 * std::atan2(2 * cxy, cxx - cyy);
    double e1 = 0, e2 = 0, bestArea = 1e300;
    ON_2dVector d1;
    for (int k = -15; k <= 15; ++k) {
        const double ang = ang0 + k * ON_PI / 60;
        const ON_2dVector a(std::cos(ang), std::sin(ang)), b(-a.y, a.x);
        double lo1 = 1e300, hi1 = -1e300, lo2 = 1e300, hi2 = -1e300;
        for (const auto& p : l.p) {
            const ON_2dVector v = p - mid;
            const double a1 = v * a, a2 = v * b;
            lo1 = std::min(lo1, a1), hi1 = std::max(hi1, a1), lo2 = std::min(lo2, a2), hi2 = std::max(hi2, a2);
        }
        // Ties (a round section) keep the first.
        if ((hi1 - lo1) * (hi2 - lo2) < bestArea * (1 - 1e-3)) bestArea = (hi1 - lo1) * (hi2 - lo2), e1 = hi1 - lo1, e2 = hi2 - lo2, d1 = a;
        if (k == -15 && bestArea > 1e299) bestArea = (hi1 - lo1) * (hi2 - lo2), e1 = hi1 - lo1, e2 = hi2 - lo2, d1 = a;
    }
    const ON_2dVector d2(-d1.y, d1.x);
    if (e1 >= e2) w = e1, t = e2, wdir = d1;
    else w = e2, t = e1, wdir = d2;
}

std::vector<std::array<int, 4>> facesOf(const ON_Mesh& m)
{
    std::vector<std::array<int, 4>> f(size_t(m.m_F.Count()));
    for (int i = 0; i < m.m_F.Count(); ++i) {
        const ON_MeshFace& F = m.m_F[i];
        f[size_t(i)] = {F.vi[0], F.vi[1], F.vi[2], F.vi[3]};
    }
    return f;
}
std::vector<ON_3dPoint> pointsOf(const ON_Mesh& m)
{
    std::vector<ON_3dPoint> v(size_t(m.m_V.Count()));
    for (int i = 0; i < m.m_V.Count(); ++i) v[size_t(i)] = ON_3dPoint(m.m_V[i]);
    return v;
}

std::vector<std::vector<ON_3dPoint>> closedLoops(const ON_Mesh& m, const ON_Plane& plane)
{
    const double size = m.BoundingBox().Diagonal().Length();
    auto loops = meshSectionLoops(pointsOf(m), facesOf(m), plane, 1e-6 * std::max(size, 1e-9));
    std::vector<std::vector<ON_3dPoint>> out;
    for (auto& l : loops)
        if (l.size() >= 4 && l.front().DistanceTo(l.back()) <= 1e-5 * std::max(size, 1e-9)) out.push_back(std::move(l));
    return out;
}

Loop2 flat(const std::vector<ON_3dPoint>& l, const ON_Plane& plane)
{
    Loop2 r;
    for (size_t i = 0; i + 1 < l.size(); ++i) {
        double s, t;
        plane.ClosestPointTo(l[i], &s, &t);
        r.p.emplace_back(s, t);
    }
    return r;
}

}  // namespace

// ---------------------------------------------------------------- sections

std::vector<SectionLoop> meshSectionsAt(const ON_Mesh& mesh, const ON_Plane& plane)
{
    std::vector<SectionLoop> out;
    for (auto& l : closedLoops(mesh, plane)) {
        SectionLoop s;
        Loop2 f = flat(l, plane);
        if (f.p.size() < 3) continue;
        const double a = signedArea(f);
        s.area = std::abs(a);
        // Area centre.
        double cx = 0, cy = 0;
        for (size_t i = 0; i < f.p.size(); ++i) {
            const ON_2dPoint &p = f.p[i], &q = f.p[(i + 1) % f.p.size()];
            const double c = p.x * q.y - q.x * p.y;
            cx += (p.x + q.x) * c, cy += (p.y + q.y) * c;
        }
        ON_2dVector wd;
        ON_2dPoint mid;
        extents(f, s.width, s.thickness, wd, mid);
        const ON_2dPoint ac = std::abs(a) > 1e-300 ? ON_2dPoint(cx / (6 * a), cy / (6 * a)) : mid;
        s.centre = plane.PointAt(ac.x, ac.y);
        s.widthDir = wd.x * plane.xaxis + wd.y * plane.yaxis;
        for (size_t i = 0; i + 1 < l.size(); ++i) s.perimeter += l[i].DistanceTo(l[i + 1]);
        for (const auto& p : l) s.box.Set(p, s.box.IsValid());
        s.points = std::move(l);
        out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end(), [](const SectionLoop& a, const SectionLoop& b) { return a.area > b.area; });
    return out;
}

SkeletonSection sectionAround(const ON_Mesh& mesh, const ON_Plane& plane, const ON_3dPoint& near)
{
    SkeletonSection s;
    s.at = near;
    s.tangent = plane.zaxis;
    double u, v;
    plane.ClosestPointTo(near, &u, &v);
    const ON_2dPoint x(u, v);
    const Loop2* best = nullptr;
    double bestArea = 1e300;
    std::vector<Loop2> flats;
    for (const auto& l : closedLoops(mesh, plane)) flats.push_back(flat(l, plane));
    // The smallest loop round the point (the outside of a hollow part, not a hole in it: holes are smaller only when
    // the point is in the hole, which a centre line is not).
    for (const auto& f : flats) {
        if (f.p.size() < 3 || !inside(f, x)) continue;
        const double a = std::abs(signedArea(f));
        if (a < bestArea) bestArea = a, best = &f;
    }
    if (!best) return s;
    s.found = true;
    s.area = bestArea;
    ON_2dVector wd;
    ON_2dPoint mid;
    extents(*best, s.width, s.thickness, wd, mid);
    s.widthDir = wd.x * plane.xaxis + wd.y * plane.yaxis;
    s.widthDir.Unitize();
    return s;
}

// ---------------------------------------------------------------- the skeleton

MeshSkeletonResult meshSkeleton(const ON_Mesh& mesh, const SkeletonSettings& S, const std::function<bool(double)>& progress)
{
    MeshSkeletonResult R;
    auto go = [&](double f) { return !progress || progress(f); };
    const std::vector<Triangle3> tris = trianglesOfMeshes({&mesh});
    if (tris.empty()) {
        R.why = "The mesh has no faces.";
        return R;
    }
    ON_BoundingBox box = mesh.BoundingBox();
    const ON_3dVector d = box.Diagonal();
    const double longest = std::max({d.x, d.y, d.z});
    double h = S.voxel > 0 ? S.voxel : longest / std::max(16, S.cells);
    // At most about 12 million voxels.
    while ((d.x / h + 5) * (d.y / h + 5) * (d.z / h + 5) > 12e6) h *= 1.1;
    R.voxel = h;
    Vox g;
    g.h = h;
    g.origin = box.m_min - ON_3dVector(2 * h, 2 * h, 2 * h);
    g.nx = size_t(std::ceil(d.x / h)) + 5, g.ny = size_t(std::ceil(d.y / h)) + 5, g.nz = size_t(std::ceil(d.z / h)) + 5;
    g.v.assign(g.nx * g.ny * g.nz, 0);
    {
        // Inside by the winding number (robust where the mesh is not quite closed or has doubled faces).
        ScalarGrid sg;
        sg.origin = g.origin, sg.h = h, sg.nx = g.nx, sg.ny = g.ny, sg.nz = g.nz;
        const TriangleTree tree(tris);
        std::vector<char> in = solidInside(tree, sg, 0, progress ? [&](double f) { return progress(0.3 * f); } : std::function<bool(double)>());
        if (in.size() != g.v.size()) return R.why = "Cancelled.", R;
        g.v.swap(in);
    }
    if (!go(0.3)) return R.why = "Cancelled.", R;

    // Distances to the outside (voxel steps), for the radius along the centre lines.
    std::vector<float> dist(g.v.size());
    for (size_t i = 0; i < g.v.size(); ++i) dist[i] = g.v[i] ? FLT_MAX : 0.0f;
    squaredDistanceTransform(dist, g.nx, g.ny, g.nz);
    std::vector<size_t> list;
    for (size_t i = 0; i < g.v.size(); ++i)
        if (g.v[i]) list.push_back(i);
    R.voxelsInside = int(list.size());
    if (std::getenv("DNURBS_SKELETON_DEBUG")) {
        std::map<int, int> band;
        for (size_t v : list) ++band[int(g.centre(v).z / 50)];
        for (auto& [b, n] : band) std::fprintf(stderr, "  z %d..: %d inside voxels\n", b * 50, n);
    }
    if (list.size() < 8) {
        R.why = "The mesh fills fewer than 8 voxels of " + num(h) + " (is it closed? a smaller Voxel= helps a small part).";
        return R;
    }
    // Keep only the biggest piece of the solid (stray specks of a generated mesh would each leave a point).
    {
        std::vector<int> comp(g.v.size(), -1);
        std::vector<size_t> sizes;
        for (size_t s0 : list) {
            if (comp[s0] >= 0) continue;
            const int c = int(sizes.size());
            size_t n = 0;
            std::vector<size_t> st{s0};
            comp[s0] = c;
            while (!st.empty()) {
                const size_t v = st.back();
                st.pop_back();
                ++n;
                const long i = long(v % g.nx), j = long((v / g.nx) % g.ny), k = long(v / (g.nx * g.ny));
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const size_t q = g.at(size_t(i + dx), size_t(j + dy), size_t(k + dz));
                            if (g.v[q] && comp[q] < 0) comp[q] = c, st.push_back(q);
                        }
            }
            sizes.push_back(n);
        }
        const int big = int(std::max_element(sizes.begin(), sizes.end()) - sizes.begin());
        std::vector<size_t> kept;
        for (size_t v : list)
            if (comp[v] == big) kept.push_back(v);
            else g.v[v] = 0;
        list.swap(kept);
    }

    // Thinning: simple points off each of the six sides in turn, ends (one neighbour) kept.
    const long sx = 1, sy = long(g.nx), sz = long(g.nx * g.ny);
    const long off6[6] = {sx, -sx, sy, -sy, sz, -sz};
    long off27[27];
    for (int p = 0; p < 27; ++p) off27[p] = (p % 3 - 1) * sx + ((p / 3) % 3 - 1) * sy + (p / 9 - 1) * sz;
    auto hood = [&](size_t v) {
        std::array<char, 27> o;
        for (int p = 0; p < 27; ++p) o[size_t(p)] = g.v[size_t(long(v) + off27[p])];
        return o;
    };
    auto neighbours = [&](size_t v) {
        int n = 0;
        for (int p = 0; p < 27; ++p)
            if (p != 13 && g.v[size_t(long(v) + off27[p])]) ++n;
        return n;
    };
    for (int round = 0; round < 4000; ++round) {
        bool changed = false;
        for (int side = 0; side < 6; ++side) {
            std::vector<size_t> cand;
            for (size_t v : list)
                if (g.v[v] && !g.v[size_t(long(v) + off6[side])]) cand.push_back(v);
            // Thin parts first (smaller distance), so the centre line stays in the middle.
            std::sort(cand.begin(), cand.end(), [&](size_t a, size_t b) { return dist[a] < dist[b]; });
            for (size_t v : cand) {
                if (neighbours(v) <= 1) continue;
                if (simple(hood(v))) g.v[v] = 0, changed = true;
            }
        }
        list.erase(std::remove_if(list.begin(), list.end(), [&](size_t v) { return !g.v[v]; }), list.end());
        if (!changed) break;
        if (!go(0.3 + 0.4 * std::min(1.0, round / 60.0))) return R.why = "Cancelled.", R;
    }

    if (std::getenv("DNURBS_SKELETON_DEBUG")) {
        std::map<int, int> band;
        for (size_t v : list) ++band[int(g.centre(v).z / 50)];
        for (auto& [b, n] : band) std::fprintf(stderr, "  z %d..: %d skeleton voxels\n", b * 50, n);
    }
    // Graph: voxels with other than two neighbours are nodes (touching ones one node); branches run between them.
    std::unordered_map<size_t, int> nodeOf;  // voxel -> node cluster
    std::vector<std::vector<size_t>> clusters;
    for (size_t v : list) {
        if (neighbours(v) == 2 || nodeOf.count(v)) continue;
        const int c = int(clusters.size());
        clusters.emplace_back();
        std::vector<size_t> st{v};
        nodeOf[v] = c;
        while (!st.empty()) {
            const size_t a = st.back();
            st.pop_back();
            clusters[size_t(c)].push_back(a);
            for (int p = 0; p < 27; ++p) {
                const size_t q = size_t(long(a) + off27[p]);
                if (p != 13 && g.v[q] && neighbours(q) != 2 && !nodeOf.count(q)) nodeOf[q] = c, st.push_back(q);
            }
        }
    }
    std::unordered_map<size_t, char> visited;
    struct RawBranch {
        int from, to;
        std::vector<size_t> vox;
    };
    std::vector<RawBranch> raw;
    auto trace = [&](int from, size_t start) {
        RawBranch b{from, -1, {}};
        size_t cur = start, prev = SIZE_MAX;
        for (;;) {
            visited[cur] = 1;
            b.vox.push_back(cur);
            // A node next to it (not the one it started from, unless it has gone a few steps: a loop).
            int nodeHit = -1;
            size_t next = SIZE_MAX;
            int nextRank = 99;
            for (int p = 0; p < 27; ++p) {
                if (p == 13) continue;
                const size_t q = size_t(long(cur) + off27[p]);
                if (!g.v[q] || q == prev) continue;
                if (auto it = nodeOf.find(q); it != nodeOf.end()) {
                    if (it->second != from || b.vox.size() > 2) nodeHit = it->second;
                    continue;
                }
                if (visited.count(q)) continue;
                const int rank = nbh().manhattan[size_t(p)];
                if (rank < nextRank) nextRank = rank, next = q;
            }
            if (nodeHit >= 0 && (next == SIZE_MAX || nodeHit != from)) {
                b.to = nodeHit;
                break;
            }
            if (next == SIZE_MAX) {
                b.to = -1;
                break;
            }
            prev = cur;
            cur = next;
        }
        raw.push_back(std::move(b));
    };
    for (int c = 0; c < int(clusters.size()); ++c)
        for (size_t a : clusters[size_t(c)])
            for (int p = 0; p < 27; ++p) {
                const size_t q = size_t(long(a) + off27[p]);
                if (p == 13 || !g.v[q] || nodeOf.count(q) || visited.count(q)) continue;
                trace(c, q);
            }
    // Loops with no node on them.
    for (size_t v : list)
        if (!nodeOf.count(v) && !visited.count(v)) {
            const int c = int(clusters.size());
            clusters.push_back({v});
            nodeOf[v] = c;
            for (int p = 0; p < 27; ++p) {
                const size_t q = size_t(long(v) + off27[p]);
                if (p != 13 && g.v[q] && !visited.count(q) && !nodeOf.count(q)) {
                    trace(c, q);
                    break;
                }
            }
        }
    // Two clusters touching each other directly (no voxel between): a branch of length 0 between them.
    if (!go(0.75)) return R.why = "Cancelled.", R;

    // Nodes at their clusters' middles.
    struct G {
        std::vector<ON_3dPoint> node;
        std::vector<double> nodeR;
        struct B {
            int from, to;
            std::vector<ON_3dPoint> pts;
            std::vector<double> r;
            bool dead = false;
        };
        std::vector<B> br;
    } G;
    auto radiusAt = [&](size_t v) { return std::sqrt(double(dist[v])) * h; };
    for (const auto& c : clusters) {
        ON_3dPoint m(0, 0, 0);
        double r = 0;
        for (size_t v : c) m += g.centre(v), r = std::max(r, radiusAt(v));
        G.node.push_back(m / double(c.size()));
        G.nodeR.push_back(r);
    }
    for (auto& b : raw) {
        if (b.to < 0) {  // ran out (a staircase leftover): an end of its own
            const int c = int(G.node.size());
            G.node.push_back(g.centre(b.vox.back()));
            G.nodeR.push_back(radiusAt(b.vox.back()));
            b.to = c;
        }
        G::B gb{b.from, b.to, {}, {}};
        gb.pts.push_back(G.node[size_t(b.from)]);
        gb.r.push_back(G.nodeR[size_t(b.from)]);
        for (size_t v : b.vox) gb.pts.push_back(g.centre(v)), gb.r.push_back(radiusAt(v));
        gb.pts.push_back(G.node[size_t(b.to)]);
        gb.r.push_back(G.nodeR[size_t(b.to)]);
        G.br.push_back(std::move(gb));
    }
    auto lengthOf = [](const std::vector<ON_3dPoint>& p) {
        double l = 0;
        for (size_t i = 1; i < p.size(); ++i) l += p[i - 1].DistanceTo(p[i]);
        return l;
    };
    auto degrees = [&] {
        std::vector<int> deg(G.node.size(), 0);
        for (const auto& b : G.br)
            if (!b.dead) ++deg[size_t(b.from)], ++deg[size_t(b.to)];
        return deg;
    };
    // Pruning twigs and joining branches through nodes of degree two, until nothing changes.
    for (int pass = 0; pass < 50; ++pass) {
        bool changed = false;
        std::vector<int> deg = degrees();
        // Twigs: an end on one side, a junction on the other, shorter than prune x the junction's radius.
        int alive = 0;
        for (const auto& b : G.br) alive += !b.dead;
        for (auto& b : G.br) {
            if (b.dead || alive <= 1) continue;
            const bool endFrom = deg[size_t(b.from)] == 1, endTo = deg[size_t(b.to)] == 1;
            if (endFrom == endTo) {
                if (endFrom && endTo && b.from != b.to) {
                    // A loose piece: dropped when small next to the whole.
                    if (lengthOf(b.pts) < 2 * S.prune * h) b.dead = true, changed = true, ++R.pruned, --alive;
                }
                continue;
            }
            const int junction = endFrom ? b.to : b.from;
            const double l = lengthOf(b.pts);
            if (l < S.prune * G.nodeR[size_t(junction)] + 2 * h) {
                b.dead = true, changed = true, ++R.pruned, --alive;
                --deg[size_t(b.from)], --deg[size_t(b.to)];
            }
        }
        deg = degrees();
        // Join at degree-2 nodes.
        for (int n = 0; n < int(G.node.size()); ++n) {
            if (deg[size_t(n)] != 2) continue;
            int a = -1, c = -1;
            for (int i = 0; i < int(G.br.size()); ++i) {
                const auto& b = G.br[size_t(i)];
                if (b.dead || (b.from != n && b.to != n)) continue;
                if (b.from == n && b.to == n) {
                    a = c = -1;
                    break;
                }
                (a < 0 ? a : c) = i;
            }
            if (a < 0 || c < 0) continue;
            auto& A = G.br[size_t(a)];
            auto& C = G.br[size_t(c)];
            if (A.to != n) std::reverse(A.pts.begin(), A.pts.end()), std::reverse(A.r.begin(), A.r.end()), std::swap(A.from, A.to);
            if (C.from != n) std::reverse(C.pts.begin(), C.pts.end()), std::reverse(C.r.begin(), C.r.end()), std::swap(C.from, C.to);
            A.pts.insert(A.pts.end(), C.pts.begin() + 1, C.pts.end());
            A.r.insert(A.r.end(), C.r.begin() + 1, C.r.end());
            A.to = C.to;
            C.dead = true;
            deg[size_t(n)] = 0;
            changed = true;
        }
        if (!changed) break;
    }
    // Branches: smoothed (ends fixed), then the nodes that are still used, renumbered.
    std::vector<int> deg = degrees();
    std::vector<int> renum(G.node.size(), -1);
    for (int n = 0; n < int(G.node.size()); ++n)
        if (deg[size_t(n)] > 0) {
            renum[size_t(n)] = int(R.nodes.size());
            R.nodes.push_back({G.node[size_t(n)], deg[size_t(n)]});
        }
    for (auto& b : G.br) {
        if (b.dead) continue;
        SkeletonBranch out;
        out.from = renum[size_t(b.from)], out.to = renum[size_t(b.to)];
        std::vector<ON_3dPoint> p = b.pts;
        for (int it = 0; it < 6 && p.size() > 4; ++it) {
            std::vector<ON_3dPoint> q = p;
            for (size_t i = 2; i + 2 < p.size(); ++i) q[i] = (p[i - 2] + p[i - 1] + p[i] + p[i + 1] + p[i + 2]) / 5.0;
            if (p.size() > 3) q[1] = (p[0] + p[1] + p[2]) / 3.0, q[p.size() - 2] = (p[p.size() - 3] + p[p.size() - 2] + p[p.size() - 1]) / 3.0;
            p.swap(q);
        }
        out.points = p;
        out.radius = b.r;
        out.length = lengthOf(p);
        R.branches.push_back(std::move(out));
    }
    // Longest first.
    std::sort(R.branches.begin(), R.branches.end(), [](const SkeletonBranch& a, const SkeletonBranch& b) { return a.length > b.length; });
    if (!go(0.85)) return R.why = "Cancelled.", R;

    // Sections across each branch.
    const int ns = std::max(1, S.sectionsPerBranch);
    for (auto& b : R.branches) {
        if (b.points.size() < 3) continue;
        std::vector<double> acc(b.points.size(), 0);
        for (size_t i = 1; i < b.points.size(); ++i) acc[i] = acc[i - 1] + b.points[i - 1].DistanceTo(b.points[i]);
        for (int k = 0; k < ns; ++k) {
            const double f = ns == 1 ? 0.5 : 0.2 + 0.6 * double(k) / double(ns - 1);
            const double at = f * b.length;
            size_t i = size_t(std::lower_bound(acc.begin(), acc.end(), at) - acc.begin());
            i = std::clamp<size_t>(i, 1, b.points.size() - 2);
            const size_t i0 = i >= 3 ? i - 3 : 0, i1 = std::min(b.points.size() - 1, i + 3);
            ON_3dVector t = b.points[i1] - b.points[i0];
            if (!t.Unitize()) continue;
            const ON_Plane plane(b.points[i], t);
            SkeletonSection s = sectionAround(mesh, plane, b.points[i]);
            s.along = acc[i];
            s.at = b.points[i];
            s.tangent = t;
            b.sections.push_back(s);
        }
    }

    // ---- card 39Y round 2: plates. A branch whose sections are much wider than thick (and than the branch's own
    // radius) runs inside a plate; touching plate branches make one plate; branches lying within its slab join it.
    {
        const size_t nb = R.branches.size();
        std::vector<int> isPlate(nb, 0);
        for (size_t i = 0; i < nb; ++i) {
            const auto& b = R.branches[i];
            double rm = 0;
            for (double r : b.radius) rm += r;
            rm /= std::max<size_t>(1, b.radius.size());
            int wide = 0, found = 0;
            for (const auto& sc : b.sections)
                if (sc.found) {
                    ++found;
                    if (sc.width > 4 * sc.thickness && sc.width > 8 * std::max(rm, h)) ++wide;
                }
            if (found && 2 * wide > found) isPlate[i] = 1;
            // Card 39T4: a branch whose sections are mostly clearly wider than thick (2.5 times) is a flat bar.
            int flatter = 0;
            for (const auto& sc : b.sections) flatter += sc.found && sc.width > 2.5 * sc.thickness;
            if (found && 2 * flatter > found) R.branches[i].flat = true;
        }
        // Groups of plate branches sharing nodes.
        std::vector<int> group(nb, -1);
        int groups = 0;
        for (size_t i = 0; i < nb; ++i) {
            if (!isPlate[i] || group[i] >= 0) continue;
            std::vector<size_t> st{i};
            group[i] = groups;
            while (!st.empty()) {
                const size_t a = st.back();
                st.pop_back();
                for (size_t j = 0; j < nb; ++j)
                    if (isPlate[j] && group[j] < 0 &&
                        (R.branches[j].from == R.branches[a].from || R.branches[j].from == R.branches[a].to || R.branches[j].to == R.branches[a].from ||
                         R.branches[j].to == R.branches[a].to))
                        group[j] = groups, st.push_back(j);
            }
            ++groups;
        }
        // Card 39T4: a plate spreads both ways. A flat bar (a chair's armrest or back slat, a strip about four times as
        // wide as thick) also has sections much wider than thick, but only across it: cut across a plate the section
        // runs over the whole plate. So a group is a plate only when its sections are mostly wider than kPlateSpread
        // thicknesses (the median); a flat bar's branches stay branches, marked flat (width x thickness in the answer).
        constexpr double kPlateSpread = 8;
        for (int gi = 0; gi < groups; ++gi) {
            std::vector<double> ratio;
            for (size_t i = 0; i < nb; ++i)
                if (group[i] == gi)
                    for (const auto& sc : R.branches[i].sections)
                        if (sc.found && sc.thickness > 0) ratio.push_back(sc.width / sc.thickness);
            if (ratio.empty()) continue;
            std::nth_element(ratio.begin(), ratio.begin() + std::ptrdiff_t(ratio.size() / 2), ratio.end());
            if (ratio[ratio.size() / 2] >= kPlateSpread) continue;
            for (size_t i = 0; i < nb; ++i)
                if (group[i] == gi) group[i] = -1, R.branches[i].flat = true;
        }
        for (int gi = 0; gi < groups; ++gi) {
            if (std::find(group.begin(), group.end(), gi) == group.end()) continue;  // taken into an earlier plate (or a flat bar)
            // Its plane: the points of its branches, least squares.
            std::vector<ON_3dPoint> pts;
            double rsum = 0;
            size_t rn = 0;
            for (size_t i = 0; i < nb; ++i)
                if (group[i] == gi)
                    for (size_t k = 0; k < R.branches[i].points.size(); ++k) {
                        pts.push_back(R.branches[i].points[k]);
                        rsum += R.branches[i].radius[std::min(k, R.branches[i].radius.size() - 1)], ++rn;
                    }
            if (pts.size() < 3) continue;
            ON_3dPoint c(0, 0, 0);
            for (const auto& p : pts) c += p;
            c = c / double(pts.size());
            double M[3][3] = {{0}};
            for (const auto& p : pts) {
                const ON_3dVector d = p - c;
                for (int a = 0; a < 3; ++a)
                    for (int b2 = 0; b2 < 3; ++b2) M[a][b2] += d[a] * d[b2];
            }
            // Smallest eigenvector by inverse-free power iteration on (trace I - M).
            const double tr = M[0][0] + M[1][1] + M[2][2];
            ON_3dVector n(0.3, 0.2, 1);
            for (int it = 0; it < 60; ++it) {
                ON_3dVector m2;
                for (int a = 0; a < 3; ++a) m2[a] = tr * n[a] - (M[a][0] * n.x + M[a][1] * n.y + M[a][2] * n.z);
                if (!m2.Unitize()) break;
                n = m2;
            }
            if (n.z < 0 || (std::abs(n.z) < 1e-9 && n.x < 0)) n = -n;
            const double thick = 2 * (rn ? rsum / double(rn) : h);
            SkeletonPlate P;
            P.centre = c, P.normal = n, P.thickness = thick;
            // Branches lying in its slab and near it join it.
            ON_BoundingBox gb;
            for (const auto& p : pts) gb.Set(p, gb.IsValid());
            gb.m_min -= ON_3dVector(2 * thick, 2 * thick, 2 * thick), gb.m_max += ON_3dVector(2 * thick, 2 * thick, 2 * thick);
            for (size_t i = 0; i < nb; ++i) {
                if (group[i] >= 0 && group[i] <= gi) continue;  // a later plate group lying in this one's slab joins it
                bool in = true;
                for (const auto& p : R.branches[i].points) in = in && std::abs((p - c) * n) < thick + 2 * h && gb.IsPointIn(p);
                if (in) group[i] = gi, R.branches[i].flat = false;  // card 39T4: so does a piece taken for a flat bar
            }
            // The outline: the mid-plane's cut, the loop round the centre (else the biggest).
            const ON_Plane mid(c, n);
            const auto loops = meshSectionsAt(mesh, mid);
            const SectionLoop* best = nullptr;
            for (const auto& L : loops) {
                Loop2 f = flat(L.points, mid);
                if (f.p.size() >= 3 && inside(f, ON_2dPoint(0, 0))) {
                    if (!best || L.area < best->area) best = &L;
                }
            }
            if (!best && !loops.empty()) best = &loops[0];
            if (best) {
                P.width = best->width, P.depth = best->thickness, P.widthDir = best->widthDir, P.area = best->area, P.box = best->box;
                P.outline = best->points;
                P.centre = best->centre;
            }
            for (size_t i = 0; i < nb; ++i) P.branches += group[i] == gi;
            R.plates.push_back(std::move(P));
        }
        // Card 39T4: a small plate whose centre lies in a bigger one's slab and box (where bars join a seat, the cut
        // there runs over the seat) is part of the bigger one.
        if (R.plates.size() > 1) {
            std::stable_sort(R.plates.begin(), R.plates.end(), [](const SkeletonPlate& a, const SkeletonPlate& b) { return a.area > b.area; });
            std::vector<SkeletonPlate> kept;
            for (auto& P : R.plates) {
                SkeletonPlate* into = nullptr;
                for (auto& K : kept) {
                    ON_BoundingBox kb = K.box;
                    const ON_3dVector grow(2 * K.thickness, 2 * K.thickness, 2 * K.thickness);
                    kb.m_min -= grow, kb.m_max += grow;
                    if (std::abs((P.centre - K.centre) * K.normal) < K.thickness + 2 * h && kb.IsPointIn(P.centre)) {
                        into = &K;
                        break;
                    }
                }
                if (into) into->branches += P.branches;
                else kept.push_back(std::move(P));
            }
            R.plates.swap(kept);
        }
        if (groups) {
            // The plates' branches out; nodes no branch uses any more out, the rest renumbered.
            std::vector<SkeletonBranch> keep;
            for (size_t i = 0; i < nb; ++i)
                if (group[i] < 0) keep.push_back(std::move(R.branches[i]));
            std::vector<int> deg(R.nodes.size(), 0);
            for (const auto& b : keep) ++deg[size_t(b.from)], ++deg[size_t(b.to)];
            std::vector<int> renum(R.nodes.size(), -1);
            std::vector<SkeletonNode> nodes;
            for (size_t n = 0; n < R.nodes.size(); ++n)
                if (deg[n]) {
                    renum[n] = int(nodes.size());
                    SkeletonNode nd = R.nodes[n];
                    // A node that met plate branches is where bars meet the plate: its degree counts the plate once.
                    const int had = nd.degree;
                    nd.degree = deg[n] + (had > deg[n] ? 1 : 0);
                    nd.onPlate = had > deg[n];
                    nodes.push_back(nd);
                }
            for (auto& b : keep) b.from = renum[size_t(b.from)], b.to = renum[size_t(b.to)];
            R.nodes.swap(nodes);
            R.branches.swap(keep);
        }
    }
    R.ok = !R.branches.empty() || !R.plates.empty();
    if (!R.ok) R.why = "The mesh thinned to a single point (a compact lump has no centre lines): fit basic shapes instead (MeshFit).";
    if (progress) progress(1);
    return R;
}

std::string skeletonText(const MeshSkeletonResult& r, size_t maxBranches)
{
    if (!r.ok) return r.why;
    int ends = 0, junctions = 0;
    for (const auto& n : r.nodes) ends += n.degree == 1 && !n.onPlate, junctions += n.degree >= 3 || n.onPlate;
    std::string t = std::to_string(r.branches.size()) + " branches between " + std::to_string(ends) + " ends and " + std::to_string(junctions) +
                    " junctions" + (r.plates.empty() ? std::string() : ", and " + std::to_string(r.plates.size()) + (r.plates.size() == 1 ? " plate" : " plates")) +
                    " (voxel " + num(r.voxel) + "; " + std::to_string(r.pruned) + " twigs from surface bumps dropped).";
    for (size_t i = 0; i < r.plates.size(); ++i) {
        const auto& P = r.plates[i];
        t += "\nPlate p" + std::to_string(i) + " (a seat, a panel: no centre lines, " + std::to_string(P.branches) + " pieces of them taken in): centre " + pt(P.centre) +
             ", normal (" + num(P.normal.x) + ", " + num(P.normal.y) + ", " + num(P.normal.z) + "), about " + num(P.thickness) + " thick; outline " +
             num(P.width) + " x " + num(P.depth) + " (width along (" + num(P.widthDir.x) + ", " + num(P.widthDir.y) + ", " + num(P.widthDir.z) + ")), area " +
             num(P.area) + ", box " + pt(P.box.m_min) + " to " + pt(P.box.m_max) + ".";
    }
    t += "\nNodes:";
    for (size_t i = 0; i < r.nodes.size(); ++i)
        t += "\n  n" + std::to_string(i) + " " +
             (r.nodes[i].onPlate ? std::string("on a plate") : r.nodes[i].degree == 1 ? std::string("end") : r.nodes[i].degree == 2 ? std::string("loop point")
                                                                                       : "junction of " + std::to_string(r.nodes[i].degree)) +
             " at " + pt(r.nodes[i].at);
    t += "\nBranches (longest first; section = width x thickness across the branch, width running along (dx, dy, dz)):";
    for (size_t i = 0; i < r.branches.size() && i < maxBranches; ++i) {
        const auto& b = r.branches[i];
        double rmin = 1e300, rmax = 0;
        for (size_t k = 1; k + 1 < b.radius.size(); ++k) rmin = std::min(rmin, b.radius[k]), rmax = std::max(rmax, b.radius[k]);
        if (rmax == 0) rmin = 0;
        t += "\n  b" + std::to_string(i) + " n" + std::to_string(b.from) + " -> n" + std::to_string(b.to) + ", length " + num(b.length) + ", from " +
             pt(b.points.front()) + " to " + pt(b.points.back()) + ", via " + pt(b.points[b.points.size() / 2]) + "; radius " + num(rmin) + "-" + num(rmax);
        if (b.flat) {
            // Card 39T4: a flat bar (a strip): its width x thickness (the middle section's, else the first found).
            const SkeletonSection* m = nullptr;
            for (const auto& s : b.sections)
                if (s.found && (!m || std::abs(s.along - 0.5 * b.length) < std::abs(m->along - 0.5 * b.length))) m = &s;
            if (m) t += "; flat bar (a strip, not a plate) " + num(m->width) + " x " + num(m->thickness);
        }
        for (const auto& s : b.sections) {
            if (!s.found) {
                t += "\n     at " + num(s.along) + ": no closed section round the centre line there";
                continue;
            }
            t += "\n     at " + num(s.along) + " " + pt(s.at) + ": " + num(s.width) + " x " + num(s.thickness) + ", width along (" + num(s.widthDir.x) + ", " +
                 num(s.widthDir.y) + ", " + num(s.widthDir.z) + ")";
        }
    }
    if (r.branches.size() > maxBranches) t += "\n  ... " + std::to_string(r.branches.size() - maxBranches) + " shorter branches not listed.";
    return t;
}

// ---------------------------------------------------------------- mirror plane, upward level

std::optional<VerticalMirror> findVerticalMirror(const ON_Mesh& mesh)
{
    const std::vector<Triangle3> tris = trianglesOfMeshes({&mesh});
    if (tris.empty()) return std::nullopt;
    // Points spread by area: each triangle's centre, every k-th, about 4000.
    std::vector<ON_3dPoint> pts;
    std::vector<double> w;
    ON_3dPoint c(0, 0, 0);
    double total = 0;
    const size_t step = std::max<size_t>(1, tris.size() / 4000);
    for (size_t i = 0; i < tris.size(); i += step) {
        const auto& T = tris[i];
        const double a = 0.5 * ON_CrossProduct(T[1] - T[0], T[2] - T[0]).Length();
        if (!(a > 0)) continue;
        const ON_3dPoint m = (T[0] + T[1] + T[2]) / 3.0;
        pts.push_back(m), w.push_back(a), c += a * m, total += a;
    }
    if (!(total > 0)) return std::nullopt;
    c = c / total;
    const TriangleTree tree(tris);
    const double diag = mesh.BoundingBox().Diagonal().Length();
    auto err = [&](double angDeg, double offset, double* maxErr) {
        const double a = angDeg * ON_PI / 180;
        const ON_3dVector n(std::cos(a), std::sin(a), 0);
        const ON_3dPoint o = c + offset * n;
        double s = 0, mx = 0;
        for (size_t i = 0; i < pts.size(); ++i) {
            const ON_3dPoint m = pts[i] - 2 * ((pts[i] - o) * n) * n;
            const double d = tree.nearest(m, 0.25 * diag).distance;
            const double dd = std::min(d, 0.25 * diag);
            s += w[i] * dd, mx = std::max(mx, dd);
        }
        if (maxErr) *maxErr = mx;
        return s / total;
    };
    double bestA = 0, bestE = 1e300;
    for (double a = 0; a < 180; a += 3)
        if (const double e = err(a, 0, nullptr); e < bestE) bestE = e, bestA = a;
    for (double a = bestA - 3; a <= bestA + 3; a += 0.5)
        if (const double e = err(a, 0, nullptr); e < bestE) bestE = e, bestA = a;
    // The offset: golden-section in +-2% of the diagonal.
    double lo = -0.02 * diag, hi = 0.02 * diag;
    for (int it = 0; it < 30; ++it) {
        const double m1 = lo + 0.382 * (hi - lo), m2 = lo + 0.618 * (hi - lo);
        if (err(bestA, m1, nullptr) < err(bestA, m2, nullptr)) hi = m2;
        else lo = m1;
    }
    const double off = 0.5 * (lo + hi);
    for (double a = bestA - 0.5; a <= bestA + 0.5; a += 0.1)
        if (const double e = err(a, off, nullptr); e < bestE) bestE = e, bestA = a;
    VerticalMirror m;
    double mx = 0;
    m.meanError = err(bestA, off, &mx);
    m.maxError = mx;
    m.angle = std::fmod(bestA + 360.0, 180.0);
    const double a = m.angle * ON_PI / 180;
    m.normal = ON_3dVector(std::cos(a), std::sin(a), 0);
    m.point = c + off * m.normal;
    m.relError = diag > 0 ? m.meanError / diag : 0;
    return m;
}

std::optional<UpwardLevel> upwardLevel(const ON_Mesh& mesh)
{
    const ON_BoundingBox box = mesh.BoundingBox();
    const double H = box.m_max.z - box.m_min.z;
    if (!(H > 0)) return std::nullopt;
    const int bins = 200;
    std::vector<double> area(bins, 0), zsum(bins, 0);
    double total = 0;
    const double cosMax = std::cos(25.0 * ON_PI / 180);
    for (const auto& T : trianglesOfMeshes({&mesh})) {
        const ON_3dVector n = ON_CrossProduct(T[1] - T[0], T[2] - T[0]);
        const double a2 = n.Length();
        if (!(a2 > 0) || n.z / a2 < cosMax) continue;
        const double z = (T[0].z + T[1].z + T[2].z) / 3;
        if (z < box.m_min.z + 0.05 * H) continue;
        const int b = std::clamp(int((z - box.m_min.z) / H * bins), 0, bins - 1);
        area[size_t(b)] += 0.5 * a2, zsum[size_t(b)] += 0.5 * a2 * z, total += 0.5 * a2;
    }
    if (!(total > 0)) return std::nullopt;
    int best = 0;
    double bestA = -1;
    for (int b = 0; b < bins; ++b) {
        double s = 0;
        for (int k = std::max(0, b - 1); k <= std::min(bins - 1, b + 1); ++k) s += area[size_t(k)];
        if (s > bestA) bestA = s, best = b;
    }
    double a = 0, z = 0;
    for (int k = std::max(0, best - 1); k <= std::min(bins - 1, best + 1); ++k) a += area[size_t(k)], z += zsum[size_t(k)];
    UpwardLevel u;
    u.z = z / a;
    u.area = a;
    u.share = a / total;
    return u;
}

}  // namespace dn
