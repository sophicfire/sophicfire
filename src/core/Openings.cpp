// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 39J2 (docs/commands/batch39_plan.md): an object's openings (see Openings.h).
#include "Openings.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <mutex>
#include <numeric>
#include <set>
#include <thread>

#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/SubDNet.h"
#include "core/SubDShape.h"

namespace dn {

namespace {

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.4g", v);
    return b;
}

// ---- Triangles with a box tree, for rays.

struct Tris {
    std::vector<ON_3dPoint> p;
    std::vector<std::array<int, 3>> t;
};

struct Bvh {
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1;  // children, or -1 for a leaf
        int first = 0, count = 0;   // a leaf's triangles in `order`
    };
    const Tris* tris = nullptr;
    std::vector<Node> nodes;
    std::vector<int> order;
    std::vector<ON_3dPoint> mid;

    explicit Bvh(const Tris& m) : tris(&m)
    {
        order.resize(m.t.size());
        std::iota(order.begin(), order.end(), 0);
        mid.resize(m.t.size());
        for (size_t i = 0; i < m.t.size(); ++i) mid[i] = (m.p[size_t(m.t[i][0])] + m.p[size_t(m.t[i][1])] + m.p[size_t(m.t[i][2])]) / 3;
        if (!order.empty()) build(0, int(order.size()));
    }
    int build(int first, int count)
    {
        Node n;
        for (int i = first; i < first + count; ++i)
            for (int k : tris->t[size_t(order[size_t(i)])]) n.box.Set(tris->p[size_t(k)], n.box.IsValid());
        const int at = int(nodes.size());
        nodes.push_back(n);
        if (count <= 4) {
            nodes[size_t(at)].first = first, nodes[size_t(at)].count = count;
            return at;
        }
        const ON_3dVector d = n.box.Diagonal();
        const int axis = d.x >= d.y && d.x >= d.z ? 0 : d.y >= d.z ? 1 : 2;
        const int half = count / 2;
        std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count,
                         [&](int a, int b) { return mid[size_t(a)][axis] < mid[size_t(b)][axis]; });
        const int l = build(first, half);
        const int r = build(first + half, count - half);
        nodes[size_t(at)].left = l, nodes[size_t(at)].right = r;
        return at;
    }
    static bool hitsBox(const ON_BoundingBox& b, const ON_3dPoint& o, const ON_3dVector& inv, double tmax)
    {
        double t0 = 0, t1 = tmax;
        for (int k = 0; k < 3; ++k) {
            double a = (b.m_min[k] - o[k]) * inv[k], c = (b.m_max[k] - o[k]) * inv[k];
            if (a > c) std::swap(a, c);
            t0 = std::max(t0, a), t1 = std::min(t1, c);
            if (t0 > t1) return false;
        }
        return true;
    }
    // Card 39K-bug: the nearest t in (tmin, tmax) where the ray o + t d meets a triangle; tmax when none.
    double firstHit(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax) const
    {
        double hi = tmax;
        if (anyHit(o, d, tmin, hi)) {  // halved down to the nearest hit (anyHit stays the one triangle test)
            double lo = tmin, top = hi;
            for (int k = 0; k < 48 && top - lo > 1e-9 * std::max(1.0, tmax); ++k) {
                const double mid = 0.5 * (lo + top);
                (anyHit(o, d, tmin, mid) ? top : lo) = mid;
            }
            return top;
        }
        return tmax;
    }
    // Whether the ray o + t d (t in (tmin, tmax)) meets a triangle.
    bool anyHit(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax) const
    {
        if (nodes.empty()) return false;
        const ON_3dVector inv(d.x != 0 ? 1 / d.x : 1e300, d.y != 0 ? 1 / d.y : 1e300, d.z != 0 ? 1 / d.z : 1e300);
        int stack[64], top = 0;  // card 77N: no allocation a ray; the tree halves its triangles, so it is under 32 deep
        stack[top++] = 0;
        while (top > 0) {
            const Node& n = nodes[size_t(stack[--top])];
            if (!hitsBox(n.box, o, inv, tmax)) continue;
            if (n.left < 0) {
                for (int i = n.first; i < n.first + n.count; ++i) {
                    const auto& T = tris->t[size_t(order[size_t(i)])];
                    const ON_3dPoint &a = tris->p[size_t(T[0])], &b = tris->p[size_t(T[1])], &c = tris->p[size_t(T[2])];
                    // Moller-Trumbore.
                    const ON_3dVector e1 = b - a, e2 = c - a, h = ON_CrossProduct(d, e2);
                    const double det = e1 * h;
                    if (std::abs(det) < 1e-20) continue;
                    const double f = 1 / det;
                    const ON_3dVector s = o - a;
                    const double u = f * (s * h);
                    if (u < 0 || u > 1) continue;
                    const ON_3dVector q = ON_CrossProduct(s, e1);
                    const double v = f * (d * q);
                    if (v < 0 || u + v > 1) continue;
                    const double t = f * (e2 * q);
                    if (t > tmin && t < tmax) return true;
                }
            } else {
                stack[top++] = n.left, stack[top++] = n.right;
            }
        }
        return false;
    }
};

Tris trisOf(const ON_Mesh& m)
{
    Tris out;
    out.p.reserve(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) out.p.push_back(m.Vertex(i));
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        out.t.push_back({f.vi[0], f.vi[1], f.vi[2]});
        if (f.IsQuad()) out.t.push_back({f.vi[0], f.vi[2], f.vi[3]});
    }
    return out;
}

// Recesses: places of the surface from which every ray leaning 65 degrees off the normal (8 round it) meets the
// object again, joined into cavities by nearness.
std::vector<OpeningRecess> recessesOf(const Tris& m, const std::vector<OpeningRim>& rims)
{
    std::vector<OpeningRecess> out;
    if (m.t.empty()) return out;
    ON_BoundingBox box;
    for (const auto& p : m.p) box.Set(p, box.IsValid());
    const double diag = std::max(box.Diagonal().Length(), 1e-12);
    const Bvh bvh(m);
    // Samples: every triangle (every k-th on a heavy mesh).
    const size_t stride = std::max<size_t>(1, m.t.size() / 40000);
    struct Sample {
        ON_3dPoint c;
        ON_3dVector n;
        double area, size;
    };
    std::vector<Sample> enclosed;
    const double lean = 65.0 * ON_PI / 180, eps = 1e-6 * diag;
    // Card 77N: the rays on every core (a chain of 259 links: 4 of get_object's 6 seconds); the places in their order after.
    auto look = [&](size_t i, std::vector<std::pair<size_t, Sample>>& found) {
        const auto& T = m.t[i];
        const ON_3dPoint &a = m.p[size_t(T[0])], &b = m.p[size_t(T[1])], &c = m.p[size_t(T[2])];
        ON_3dVector n = ON_CrossProduct(b - a, c - a);
        const double area = n.Length() / 2;
        if (!(area > 1e-14 * diag * diag) || !n.Unitize()) return;
        const ON_3dPoint o = (a + b + c) / 3 + 1e-5 * diag * n;
        ON_3dVector u = ON_CrossProduct(n, std::abs(n.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis);
        u.Unitize();
        const ON_3dVector v = ON_CrossProduct(n, u);
        bool all = true;
        for (int k = 0; k < 8 && all; ++k) {
            const double az = k * ON_PI / 4;
            const ON_3dVector d = std::cos(lean) * n + std::sin(lean) * (std::cos(az) * u + std::sin(az) * v);
            all = bvh.anyHit(o, d, eps, 4 * diag);
        }
        if (all) {
            const double size = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
            found.push_back({i, Sample{(a + b + c) / 3, n, area * double(stride), size * std::sqrt(double(stride))}});
        }
    };
    {
        const size_t samples = (m.t.size() + stride - 1) / stride;
        const size_t threads = samples > 2000 ? std::max(1u, std::thread::hardware_concurrency()) : 1;
        std::vector<std::vector<std::pair<size_t, Sample>>> each(threads);
        std::atomic<size_t> next{0};
        auto work = [&](size_t t) {
            for (size_t k; (k = next.fetch_add(256)) < samples;)
                for (size_t j = k; j < std::min(samples, k + 256); ++j) look(j * stride, each[t]);
        };
        std::vector<std::thread> pool;
        for (size_t t = 1; t < threads; ++t) pool.emplace_back(work, t);
        work(0);
        for (std::thread& t : pool) t.join();
        std::vector<std::pair<size_t, Sample>> found;
        for (auto& e : each) found.insert(found.end(), e.begin(), e.end());
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& f : found) enclosed.push_back(f.second);
    }
    if (enclosed.empty()) return out;
    // Joined by nearness (within 1.5 of the larger triangle's size): a grid of cells that size.
    double cell = 0;
    for (const auto& s : enclosed) cell = std::max(cell, 1.5 * s.size);
    cell = std::max(cell, 1e-9 * diag);
    std::map<std::array<long long, 3>, std::vector<int>> grid;
    auto key = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{(long long)std::floor(p.x / cell), (long long)std::floor(p.y / cell), (long long)std::floor(p.z / cell)};
    };
    for (size_t i = 0; i < enclosed.size(); ++i) grid[key(enclosed[i].c)].push_back(int(i));
    std::vector<int> up(enclosed.size());
    std::iota(up.begin(), up.end(), 0);
    auto root = [&](int i) {
        while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])];
        return i;
    };
    for (size_t i = 0; i < enclosed.size(); ++i) {
        const auto k = key(enclosed[i].c);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid.find({k[0] + dx, k[1] + dy, k[2] + dz});
                    if (it == grid.end()) continue;
                    for (int j : it->second) {
                        if (size_t(j) <= i) continue;
                        const double link = 1.5 * std::max(enclosed[i].size, enclosed[size_t(j)].size);
                        if (enclosed[i].c.DistanceTo(enclosed[size_t(j)].c) <= link) up[size_t(root(int(i)))] = root(j);
                    }
                }
    }
    std::map<int, std::vector<int>> groups;
    for (size_t i = 0; i < enclosed.size(); ++i) groups[root(int(i))].push_back(int(i));
    double total = 0;
    for (const auto& s : enclosed) total += s.area;
    for (const auto& [r, list] : groups) {
        OpeningRecess x;
        ON_3dVector c(0, 0, 0), n(0, 0, 0);
        for (int i : list) {
            const auto& s = enclosed[size_t(i)];
            c += s.area * ON_3dVector(s.c);
            n += s.area * s.n;
            x.area += s.area;
        }
        // A few stray places (a sharp inside corner) are no cavity: at least 3 samples. A cavity has a floor facing out of
        // its mouth, so its normals add up to a way out; the walls of a tunnel through (no floor) cancel out: not a recess.
        if (list.size() < 3 || !(x.area > 0) || n.Length() < 0.1 * x.area || !n.Unitize()) continue;
        x.centre = ON_3dPoint(c / x.area);
        x.axis = n;
        double lo = 1e300, hi = -1e300, rad = 0;
        for (int i : list) {
            const ON_3dVector d = enclosed[size_t(i)].c - x.centre;
            const double along = d * n;
            lo = std::min(lo, along), hi = std::max(hi, along);
            rad = std::max(rad, (d - along * n).Length());
        }
        x.depth = hi - lo;
        x.width = 2 * rad;
        // Card 39K-bug: the depth from the mouth's rim to the floor along the way out (the enclosed places above stop well
        // below the rim: a cup pushed in 80 was said 4.26 deep). The floor: straight down the axis from the middle; the
        // rim: going up the axis, where rays across stop meeting the walls (6 of 8 miss within twice the width).
        if (x.width > 0) {
            const double reach = 4 * diag;
            const double tDown = bvh.firstHit(x.centre, -n, eps, reach);
            if (tDown < reach) {
                const ON_3dPoint floor = x.centre - tDown * n;
                ON_3dVector u = ON_CrossProduct(n, std::abs(n.z) < 0.9 ? ON_3dVector::ZAxis : ON_3dVector::XAxis);
                u.Unitize();
                const ON_3dVector v = ON_CrossProduct(n, u);
                const double across = 2 * x.width;
                auto enclosedAt = [&](double s) {
                    const ON_3dPoint p = floor + s * n;
                    int misses = 0;
                    for (int k = 0; k < 8; ++k) {
                        const double az = k * ON_PI / 4;
                        if (!bvh.anyHit(p, std::cos(az) * u + std::sin(az) * v, eps, across)) ++misses;
                    }
                    return misses < 6;
                };
                const double step = std::max(x.width / 20, 1e-4 * diag);
                double inside = std::min(step, 0.5 * x.width), outside = -1;
                if (enclosedAt(inside)) {
                    int tries = 0;
                    for (double s = inside + step; s < reach && tries < 4000; s += step, ++tries) {
                        if (!enclosedAt(s)) {
                            outside = s;
                            break;
                        }
                        inside = s;
                    }
                    if (outside > 0) {
                        for (int k = 0; k < 30; ++k) {
                            const double mid = 0.5 * (inside + outside);
                            (enclosedAt(mid) ? inside : outside) = mid;
                        }
                        x.depth = 0.5 * (inside + outside);
                    }
                }
            }
        }
        if (!(x.width > 1e-3 * diag) && !(x.depth > 1e-3 * diag)) continue;
        // The inside of a cup made as an open shell: the same opening as its rim (said once, as the rim).
        bool rim = false;
        for (const auto& R : rims) {
            if (R.normal.IsZero()) continue;
            const double dn = n * R.normal;
            if (std::abs(dn) < 1e-6) continue;
            const double t = ((R.centre - x.centre) * R.normal) / dn;
            if (t < 0) continue;
            if ((x.centre + t * n).DistanceTo(R.centre) <= 0.6 * R.across) rim = true;
        }
        if (!rim) out.push_back(x);
    }
    (void)total;
    std::sort(out.begin(), out.end(), [](const OpeningRecess& a, const OpeningRecess& b) { return a.area > b.area; });
    return out;
}

void finishRim(OpeningRim& r, const std::vector<ON_3dPoint>& ordered, bool orderedLoop)
{
    if (ordered.empty()) return;
    ON_3dVector c(0, 0, 0);
    for (const auto& p : ordered) c += ON_3dVector(p);
    r.centre = ON_3dPoint(c / double(ordered.size()));
    const size_t step = std::max<size_t>(1, ordered.size() / 300);
    for (size_t i = 0; i < ordered.size(); i += step)
        for (size_t j = i + step; j < ordered.size(); j += step) r.across = std::max(r.across, ordered[i].DistanceTo(ordered[j]));
    if (orderedLoop) {
        ON_3dVector n(0, 0, 0);
        for (size_t i = 0; i < ordered.size(); ++i) n += ON_CrossProduct(ordered[i] - r.centre, ordered[(i + 1) % ordered.size()] - r.centre);
        if (n.Unitize()) r.normal = n;
    }
}

// Rims of a mesh: its naked topology edges, joined at their ends and walked round.
std::vector<OpeningRim> meshRims(const ON_Mesh& m, int* genus)
{
    std::vector<OpeningRim> out;
    const ON_MeshTopology& t = m.Topology();
    const int nv = t.m_topv.Count(), ne = t.m_tope.Count();
    auto pos = [&](int tv) { return t.m_topv[tv].m_vi && t.m_topv[tv].m_v_count ? ON_3dPoint(m.Vertex(t.m_topv[tv].m_vi[0])) : ON_3dPoint::Origin; };
    std::map<int, std::vector<int>> next;  // naked edges at each vertex
    for (int e = 0; e < ne; ++e)
        if (t.m_tope[e].m_topf_count == 1) next[t.m_tope[e].m_topvi[0]].push_back(e), next[t.m_tope[e].m_topvi[1]].push_back(e);
    std::vector<char> used(size_t(ne), 0);
    for (int e0 = 0; e0 < ne; ++e0) {
        if (t.m_tope[e0].m_topf_count != 1 || used[size_t(e0)]) continue;
        OpeningRim r;
        std::vector<ON_3dPoint> pts;
        int e = e0, v = t.m_tope[e0].m_topvi[0];
        bool loop = true;
        for (int guard = 0; guard < ne + 1; ++guard) {
            used[size_t(e)] = 1;
            const int w = t.m_tope[e].m_topvi[0] == v ? t.m_tope[e].m_topvi[1] : t.m_tope[e].m_topvi[0];
            pts.push_back(pos(v));
            r.perimeter += pos(v).DistanceTo(pos(w));
            ++r.edges;
            v = w;
            int nextEdge = -1;
            for (int f : next[v])
                if (!used[size_t(f)]) nextEdge = f;
            if (nextEdge < 0) {
                loop = next[v].size() == 2;
                break;
            }
            e = nextEdge;
        }
        finishRim(r, pts, loop);
        out.push_back(r);
    }
    if (genus) {
        // chi = V - E + F = 2p - 2g - b over its pieces.
        std::vector<int> up(static_cast<size_t>(nv));
        std::iota(up.begin(), up.end(), 0);
        auto root = [&](int i) {
            while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])];
            return i;
        };
        for (int e = 0; e < ne; ++e) up[size_t(root(t.m_tope[e].m_topvi[0]))] = root(t.m_tope[e].m_topvi[1]);
        std::set<int> pieces;
        for (int v = 0; v < nv; ++v) pieces.insert(root(v));
        const int chi = nv - ne + m.FaceCount();
        *genus = std::max(0, (2 * int(pieces.size()) - int(out.size()) - chi) / 2);
    }
    return out;
}

// Rims of a SubD: its net's open edges in chains, at their limit points (the smooth surface's rim).
std::vector<OpeningRim> subdRims(const ON_SubD& s, const SubDNet& net, int* genus)
{
    std::vector<OpeningRim> out;
    std::vector<std::pair<int, int>> open;
    int edges = 0;
    for (const auto& [e, uses] : net.edges()) {
        ++edges;
        if (uses == 1) open.push_back(e);
    }
    const LimitPoints L = limitPoints(s);
    auto at = [&](int i) { return size_t(i) < L.p.size() ? L.p[size_t(i)] : net.pts[size_t(i)]; };
    if (!open.empty())
        for (const EdgeChain& c : openEdgeChains(net, open)) {
            OpeningRim r;
            std::vector<ON_3dPoint> pts;
            for (int i : c.pts) pts.push_back(at(i));
            for (size_t i = 0; i + 1 < pts.size(); ++i) r.perimeter += pts[i].DistanceTo(pts[i + 1]);
            if (c.closed && pts.size() > 1) r.perimeter += pts.back().DistanceTo(pts.front());
            r.edges = int(c.pts.size()) - (c.closed ? 0 : 1);
            finishRim(r, pts, c.closed);
            out.push_back(r);
        }
    if (genus) {
        std::vector<int> up(net.pts.size());
        std::iota(up.begin(), up.end(), 0);
        auto root = [&](int i) {
            while (up[size_t(i)] != i) i = up[size_t(i)] = up[size_t(up[size_t(i)])];
            return i;
        };
        std::set<int> usedPts;
        for (const auto& F : net.faces)
            for (size_t i = 0; i < F.size(); ++i) {
                up[size_t(root(F[i]))] = root(F[(i + 1) % F.size()]);
                usedPts.insert(F[i]);
            }
        std::set<int> pieces;
        for (int v : usedPts) pieces.insert(root(v));
        const int chi = int(usedPts.size()) - edges + int(net.faces.size());
        *genus = std::max(0, (2 * int(pieces.size()) - int(out.size()) - chi) / 2);
    }
    return out;
}

}  // namespace

std::string OpeningsReport::text() const
{
    if (!measured) return "not measured: " + why;
    const int n = count();
    std::string s = std::to_string(n) + (n == 1 ? " opening" : " openings");
    std::vector<std::string> parts;
    if (!rims.empty()) {
        std::string t = std::to_string(rims.size()) + (rims.size() == 1 ? " open rim (a loop of open edges, " : " open rims (loops of open edges, ");
        for (size_t i = 0; i < rims.size() && i < 4; ++i) t += (i ? "; " : "") + num(rims[i].across) + " across";
        if (rims.size() > 4) t += "; ...";
        parts.push_back(t + ")");
    }
    if (!recesses.empty()) {
        std::string t = std::to_string(recesses.size()) +
                        (recesses.size() == 1 ? " recess mouth (a cavity in the closed surface, " : " recess mouths (cavities in the closed surface, ");
        for (size_t i = 0; i < recesses.size() && i < 4; ++i)
            t += (i ? "; " : "") + std::string("about ") + num(recesses[i].width) + " across, " + num(recesses[i].depth) + " deep (rim to floor)";
        if (recesses.size() > 4) t += "; ...";
        parts.push_back(t + ")");
    }
    if (!parts.empty()) {
        s += ": " + parts[0];
        for (size_t i = 1; i < parts.size(); ++i) s += " and " + parts[i];
    }
    if (through > 0) s += "; " + std::to_string(through) + (through == 1 ? " hole through" : " holes through") + " (not counted as openings)";
    if (!recessesLooked) s += " (recesses not looked for: too heavy)";
    return s;
}

OpeningsReport openingsOf(const ON_Geometry& g)
{
    OpeningsReport r;
    ON_Mesh mesh;
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* brep = ON_Brep::Cast(&g);
    if (const auto* x = ON_Extrusion::Cast(&g)) {
        holder.reset(x->BrepForm());
        brep = holder.get();
    }
    if (const auto* s = ON_SubD::Cast(&g)) {
        const SubDNet net = subdNet(*s);
        if (net.faces.empty()) return r.why = "the SubD has no faces", r;
        r.rims = subdRims(*s, net, &r.through);
        mesh = subdSurfaceMesh(*s, s->FaceCount() > 4000 ? 1 : 2);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        if (m->FaceCount() == 0) return r.why = "the mesh has no faces", r;
        r.rims = meshRims(*m, &r.through);
        mesh = *m;
    } else if (brep) {
        if (brep->m_F.Count() == 0) return r.why = "no faces", r;
        mesh = closedMesh(*brep, displaySettings(*brep));
        r.rims = meshRims(mesh, &r.through);
    } else {
        return r.why = "openings are counted on SubDs, meshes and polysurfaces", r;
    }
    r.measured = true;
    if (mesh.FaceCount() > 0 && mesh.FaceCount() <= 400000) {
        r.recessesLooked = true;
        r.recesses = recessesOf(trisOf(mesh), r.rims);
    }
    return r;
}

OpeningsReport openingsOf(const std::shared_ptr<const ON_Geometry>& g)
{
    static std::mutex lock;
    static std::weak_ptr<const ON_Geometry> last;
    static OpeningsReport lastResult;
    if (!g) return {};
    {
        std::lock_guard<std::mutex> hold(lock);
        if (last.lock() == g) return lastResult;
    }
    OpeningsReport r = openingsOf(*g);
    std::lock_guard<std::mutex> hold(lock);
    last = g, lastResult = r;
    return r;
}

Info openingsInfo(const OpeningsReport& r)
{
    Info i = Info::mapOf();
    if (!r.measured) {
        i.set("summary", Info::of(r.text()));
        return i;
    }
    i.set("count", Info::of(r.count()));
    i.set("open_rims", Info::of(int(r.rims.size())));
    if (r.recessesLooked) i.set("recesses", Info::of(int(r.recesses.size())));
    if (r.through >= 0) i.set("through", Info::of(r.through));
    std::vector<Info> list;
    for (const auto& x : r.rims) {
        Info e = Info::mapOf();
        e.set("kind", Info::of("open rim"));
        e.set("centre", Info::of(x.centre));
        e.set("across", Info::of(x.across));
        e.set("perimeter", Info::of(x.perimeter));
        if (!x.normal.IsZero()) e.set("normal", Info::of(x.normal));
        list.push_back(std::move(e));
    }
    for (const auto& x : r.recesses) {
        Info e = Info::mapOf();
        e.set("kind", Info::of("recess mouth"));
        e.set("centre", Info::of(x.centre));
        e.set("axis", Info::of(x.axis));
        e.set("across", Info::of(x.width));
        e.set("depth", Info::of(x.depth));
        list.push_back(std::move(e));
    }
    if (!list.empty()) i.set("list", Info::listOf(std::move(list)));
    i.set("summary", Info::of(r.text()));
    i.set("note", Info::of("open rims: loops of open edges (the surface has a hole there); recess mouths: cavities in a closed "
                           "surface found by rays (every ray leaning 65 degrees off the normal meets the object again), their "
                           "width across the cavity, depth from the mouth's rim to its floor along its axis; holes through are not openings"));
    return i;
}

}  // namespace dn
