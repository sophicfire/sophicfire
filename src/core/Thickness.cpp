// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "Thickness.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <thread>

#include "core/CurvatureAnalysis.h"
#include "core/DraftAngle.h"

namespace dn {

namespace {

struct Tri {
    ON_3dPoint a, b, c;
    ON_3dVector out;  // facing out of the object (as the mesh's normals do)
};

// A bounding volume tree over the triangles, for casting many rays.
struct Bvh {
    struct Node {
        ON_BoundingBox box;
        int left = -1, right = -1;  // children; -1: a leaf
        int first = 0, count = 0;   // its triangles (in `order`)
    };
    std::vector<Tri> tris;
    std::vector<int> order;
    std::vector<Node> nodes;

    explicit Bvh(std::vector<Tri> t) : tris(std::move(t))
    {
        order.resize(tris.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
        if (!tris.empty()) build(0, int(tris.size()));
    }

    static ON_3dPoint middle(const Tri& t) { return (t.a + t.b + t.c) / 3; }

    int build(int first, int count)
    {
        Node n;
        n.first = first, n.count = count;
        for (int i = first; i < first + count; ++i) {
            const Tri& t = tris[size_t(order[size_t(i)])];
            n.box.Set(t.a, true), n.box.Set(t.b, true), n.box.Set(t.c, true);
        }
        const int at = int(nodes.size());
        nodes.push_back(n);
        if (count <= 8) return at;
        const ON_3dVector size = n.box.Diagonal();
        const int axis = size.x > size.y ? (size.x > size.z ? 0 : 2) : (size.y > size.z ? 1 : 2);
        const int half = count / 2;
        std::nth_element(order.begin() + first, order.begin() + first + half, order.begin() + first + count,
                         [&](int x, int y) { return middle(tris[size_t(x)])[axis] < middle(tris[size_t(y)])[axis]; });
        const int l = build(first, half), r = build(first + half, count - half);
        nodes[size_t(at)].left = l, nodes[size_t(at)].right = r;
        return at;
    }

    static bool hitsBox(const ON_BoundingBox& b, const ON_3dPoint& o, const ON_3dVector& inv, double far)
    {
        double t0 = 0, t1 = far;
        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(inv[i])) {  // running parallel to this axis (+0 or -0): inside the slab or never in it
                if (o[i] < b.m_min[i] - 1e-12 * (1 + std::abs(o[i])) || o[i] > b.m_max[i] + 1e-12 * (1 + std::abs(o[i]))) return false;
                continue;
            }
            double ta = (b.m_min[i] - o[i]) * inv[i], tb = (b.m_max[i] - o[i]) * inv[i];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta), t1 = std::min(t1, tb);
            if (t0 > t1) return false;
        }
        return true;
    }

    // The nearest hit along the ray beyond `skip` (rays grazing a triangle's plane pass it); infinity when none.
    // `facing`: how squarely the ray leaves through that triangle (its outward normal . the ray, 0..1).
    double cast(const ON_3dPoint& o, const ON_3dVector& d, double skip, double* facing = nullptr) const
    {
        double best = std::numeric_limits<double>::infinity();
        if (facing) *facing = 0;
        if (nodes.empty()) return best;
        const ON_3dVector inv(1 / d.x, 1 / d.y, 1 / d.z);
        int stack[64], top = 0;
        stack[top++] = 0;
        while (top) {
            const Node& n = nodes[size_t(stack[--top])];
            if (!hitsBox(n.box, o, inv, best)) continue;
            if (n.left < 0) {
                for (int i = n.first; i < n.first + n.count; ++i) {
                    const Tri& t = tris[size_t(order[size_t(i)])];
                    const ON_3dVector e1 = t.b - t.a, e2 = t.c - t.a, h = ON_CrossProduct(d, e2);
                    const double det = e1 * h;
                    if (std::abs(det) < 1e-12 * e1.Length() * e2.Length()) continue;  // along its plane
                    const double f = 1 / det;
                    const ON_3dVector s = o - t.a;
                    const double u = f * (s * h);
                    if (u < -1e-9 || u > 1 + 1e-9) continue;
                    const ON_3dVector q = ON_CrossProduct(s, e1);
                    const double v = f * (d * q);
                    if (v < -1e-9 || u + v > 1 + 1e-9) continue;
                    const double dist = f * (e2 * q);
                    // Only where the ray leaves the object: the far side (not a neighbour of the start on the near side).
                    if (dist > skip && dist < best && t.out * d > 0) {
                        best = dist;
                        if (facing) {
                            ON_3dVector n = t.out;
                            *facing = n.Unitize() ? n * d : 0;
                        }
                    }
                }
            } else if (top + 2 <= 64) {
                stack[top++] = n.left;
                stack[top++] = n.right;
            }
        }
        return best;
    }

    static double boxDistance(const ON_BoundingBox& b, const ON_3dPoint& p)
    {
        double s = 0;
        for (int i = 0; i < 3; ++i) {
            const double d = std::max({b.m_min[i] - p[i], 0.0, p[i] - b.m_max[i]});
            s += d * d;
        }
        return std::sqrt(s);
    }

    static double triangleDistance(const ON_3dPoint& p, const Tri& t)
    {
        // The closest point on the triangle (by its regions: corners, sides, inside).
        const ON_3dVector ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
        const double d1 = ab * ap, d2 = ac * ap;
        if (d1 <= 0 && d2 <= 0) return p.DistanceTo(t.a);
        const ON_3dVector bp = p - t.b;
        const double d3 = ab * bp, d4 = ac * bp;
        if (d3 >= 0 && d4 <= d3) return p.DistanceTo(t.b);
        const double vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return p.DistanceTo(t.a + (d1 / (d1 - d3)) * ab);
        const ON_3dVector cp = p - t.c;
        const double d5 = ab * cp, d6 = ac * cp;
        if (d6 >= 0 && d5 <= d6) return p.DistanceTo(t.c);
        const double vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return p.DistanceTo(t.a + (d2 / (d2 - d6)) * ac);
        const double va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return p.DistanceTo(t.b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (t.c - t.b));
        const double den = 1 / (va + vb + vc);
        return p.DistanceTo(t.a + (vb * den) * ab + (vc * den) * ac);
    }

    // Whether some triangle is nearer to p than `limit`. (2026-12-30: this alone is asked, not the distance: from the
    // middle of a ball every triangle is as far as the others, and looking for the nearest went through them all.)
    bool nearerThan(const ON_3dPoint& p, double limit) const
    {
        if (nodes.empty()) return false;
        int stack[64], top = 0;
        stack[top++] = 0;
        while (top) {
            const Node& n = nodes[size_t(stack[--top])];
            if (boxDistance(n.box, p) >= limit) continue;
            if (n.left < 0) {
                for (int i = n.first; i < n.first + n.count; ++i)
                    if (triangleDistance(p, tris[size_t(order[size_t(i)])]) < limit) return true;
            } else if (top + 2 <= 64) {
                // The nearer child last (looked at first).
                const double dl = boxDistance(nodes[size_t(n.left)].box, p), dr = boxDistance(nodes[size_t(n.right)].box, p);
                stack[top++] = dl < dr ? n.right : n.left;
                stack[top++] = dl < dr ? n.left : n.right;
            }
        }
        return false;
    }
};

// The mesh with its long triangles cut into smaller ones (a flat face's mesh has only its corners, and the thickness
// can change right across it: a wall in from a solid corner), normals blended across each triangle.
std::shared_ptr<const DisplayMesh> refined(const DisplayMesh& m, double longest)
{
    auto out = std::make_shared<DisplayMesh>();
    auto tri = [&](int ia, int ib, int ic) {
        const ON_3dPoint &a = m.vertices[size_t(ia)], &b = m.vertices[size_t(ib)], &c = m.vertices[size_t(ic)];
        const double edge = std::max({a.DistanceTo(b), b.DistanceTo(c), c.DistanceTo(a)});
        const int k = std::clamp(int(std::ceil(edge / longest)), 1, 24);
        const ON_3dVector &na = m.normals[size_t(ia)], &nb = m.normals[size_t(ib)], &nc = m.normals[size_t(ic)];
        const int base = int(out->vertices.size());
        // Rows i = 0..k from a towards b, each with k - i + 1 points towards c.
        auto index = [&](int i, int j) { return base + i * (k + 1) - i * (i - 1) / 2 + j; };
        for (int i = 0; i <= k; ++i)
            for (int j = 0; j <= k - i; ++j) {
                const double u = double(i) / k, v = double(j) / k, w = 1 - u - v;
                out->vertices.push_back(w * a + u * ON_3dVector(b) + v * ON_3dVector(c));
                ON_3dVector n = w * na + u * nb + v * nc;
                n.Unitize();
                out->normals.push_back(n);
            }
        for (int i = 0; i < k; ++i)
            for (int j = 0; j < k - i; ++j) {
                out->faces.push_back({index(i, j), index(i + 1, j), index(i, j + 1), index(i, j + 1)});
                if (j + 1 < k - i) out->faces.push_back({index(i + 1, j), index(i + 1, j + 1), index(i, j + 1), index(i, j + 1)});
            }
    };
    for (const auto& f : m.faces) {
        tri(f[0], f[1], f[2]);
        if (f[2] != f[3]) tri(f[0], f[2], f[3]);
    }
    return out;
}

bool closedSolid(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b->IsSolid();
    if (const auto* m = ON_Mesh::Cast(&g)) return m->IsClosed();
    return false;
}

}  // namespace

namespace {
using ThicknessCache = std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ThicknessMesh>>>;
std::pair<std::mutex, ThicknessCache>& thicknessCache()
{
    static std::pair<std::mutex, ThicknessCache> c;
    return c;
}
}  // namespace

size_t clearThicknessMeshes()
{
    auto& [m, cache] = thicknessCache();
    std::lock_guard<std::mutex> lock(m);
    size_t bytes = 0;
    for (const auto& [k, v] : cache)
        if (v.second) bytes += (v.second->mesh ? meshBytes(*v.second->mesh) : 0) + 2 * v.second->thickness.size() * sizeof(double);
    cache.clear();
    return bytes;
}

std::shared_ptr<const ThicknessMesh> cachedThicknessMesh(const std::shared_ptr<const ON_Geometry>& g)
{
    if (!g || !closedSolid(*g)) return nullptr;
    auto& [m, cache] = thicknessCache();
    {
        std::lock_guard<std::mutex> lock(m);
        auto it = cache.find(g.get());
        if (it != cache.end() && !it->second.first.expired() && it->second.first.lock() == g) return it->second.second;
        for (auto e = cache.begin(); e != cache.end();) e = e->second.first.expired() ? cache.erase(e) : std::next(e);
    }
    auto out = std::make_shared<ThicknessMesh>();
    const double longest = std::max(g->BoundingBox().Diagonal().Length(), 1e-9) / 60;
    std::shared_ptr<const DisplayMesh> base;
    if (const auto* b = ON_Brep::Cast(g.get())) {
        // Batch 35 (34F issue 5): a polysurface meshed with its cells no longer than the sixtieth, so every vertex lies
        // on the surface. Cutting the draft mesh's cells smaller left the new points on the flat cells: on a large
        // saddle shell they stood up to 90 off the surface and the 250 wall read 160 to 340.
        MeshSettings set = displaySettings(*b);
        set.maxAngle = 5;
        set.maxEdge = longest;
        base = std::make_shared<const DisplayMesh>(displayOf(closedMesh(*b, set)));
    } else {
        base = draftMesh(g);
    }
    if (!base) return nullptr;
    out->mesh = refined(*base, longest);
    const DisplayMesh& mesh = *out->mesh;
    std::vector<Tri> tris;
    const size_t n = mesh.vertices.size();
    out->area.assign(n, 0.0);
    for (const auto& f : mesh.faces) {
        auto add = [&](int a, int b, int c) {
            Tri t{mesh.vertices[size_t(a)], mesh.vertices[size_t(b)], mesh.vertices[size_t(c)], ON_3dVector::ZeroVector};
            t.out = ON_CrossProduct(t.b - t.a, t.c - t.a);
            if (t.out * (mesh.normals[size_t(a)] + mesh.normals[size_t(b)] + mesh.normals[size_t(c)]) < 0) t.out = -t.out;
            const double ar = 0.5 * ON_CrossProduct(t.b - t.a, t.c - t.a).Length();
            for (int k : {a, b, c}) out->area[size_t(k)] += ar / 3;
            tris.push_back(t);
        };
        add(f[0], f[1], f[2]);
        if (f[2] != f[3]) add(f[0], f[2], f[3]);
    }
    const Bvh bvh(std::move(tris));
    const ON_BoundingBox box = g->BoundingBox();
    const double skip = 1e-7 * std::max(box.Diagonal().Length(), 1e-9);
    out->thickness.assign(n, std::numeric_limits<double>::quiet_NaN());
    // 2026-12-30: on the cores there are but one (a 370 000 face mesh took half a minute on one); each vertex on its own, so the
    // readings are the same.
    const size_t workers = n < 4000 ? 1 : std::clamp<size_t>(std::max(std::thread::hardware_concurrency(), 2u) - 1, 1, 8);
    std::vector<char> ranAlong(n, 0);  // rays that ran along a wall (batch 35, below)
    // A ray that leaves at a slant (more than 75 degrees off the far side's normal) is not across a wall: it runs along
    // the object, as from a point on an open rim's edge down past the curved or flat side it meets there (a bowl's rim
    // read 0.003, a box's rim 0.33). Those points get no reading.
    constexpr double kSquarely = 0.26;
    std::atomic<size_t> next{0};
    auto cast = [&] {
        for (size_t from; (from = next.fetch_add(512)) < n;)
            for (size_t i = from; i < std::min(n, from + 512); ++i) {
                ON_3dVector d = -mesh.normals[i];  // into the object
                if (!d.Unitize()) continue;
                double facing = 0;
                double t = bvh.cast(mesh.vertices[i], d, skip, &facing);
                if (!std::isfinite(t)) t = bvh.cast(mesh.vertices[i], -d, skip, &facing), d = -d;  // a face turned the other way
                if (!std::isfinite(t) || facing < kSquarely) continue;
                out->thickness[i] = t;
                // Batch 35 (34F issue 5): a ray across a wall has the wall's middle half its length from either side; one that
                // ran along a wall instead (from a thin shell's narrow rim face lengthwise through the shell) passes close to
                // the surface half way: its middle nearer the surface than an eighth of its length. Marked here; dropped below
                // when it is also far longer than the walls round it.
                const ON_3dPoint mid = mesh.vertices[i] + (0.5 * t) * d;
                if (bvh.nearerThan(mid, 0.125 * t)) ranAlong[i] = 1;
            }
    };
    std::vector<std::thread> others;
    for (size_t w = 1; w < workers; ++w) others.emplace_back(cast);
    cast();
    for (std::thread& t : others) t.join();
    std::vector<size_t> along;
    for (size_t i = 0; i < n; ++i)
        if (ranAlong[i]) along.push_back(i);
    // Those along a wall and more than twice the median reading get none (a 250 shell read 24099 at its rims). Short
    // ones stay: a solid's wall read right at its edge (the ray in the side face) is still the wall.
    if (!along.empty()) {
        std::vector<double> all;
        for (double v : out->thickness)
            if (std::isfinite(v)) all.push_back(v);
        std::nth_element(all.begin(), all.begin() + long(all.size() / 2), all.end());
        const double median = all[all.size() / 2];
        for (size_t i : along)
            if (out->thickness[i] > 2 * median) out->thickness[i] = std::numeric_limits<double>::quiet_NaN();
    }
    std::lock_guard<std::mutex> lock(m);
    cache[g.get()] = {g, out};
    return out;
}

void thicknessColour(double value, double lo, double hi, float rgb[3])
{
    const double t = hi > lo ? std::clamp((value - lo) / (hi - lo), 0.0, 1.0) : 0.5;
    curvatureColour(1 - t, rgb);  // thin red ... thick blue
}

ThicknessSummary summarizeThickness(const std::vector<std::shared_ptr<const ON_Geometry>>& objects, double thinBelow)
{
    ThicknessSummary s;
    double total = 0, thin = 0;
    for (const auto& g : objects) {
        const auto t = cachedThicknessMesh(g);
        if (!t) continue;
        for (size_t i = 0; i < t->thickness.size(); ++i) {
            const double v = t->thickness[i];
            if (!std::isfinite(v)) continue;
            if (!s.any) s.thinnest = s.thickest = v, s.any = true;
            s.thinnest = std::min(s.thinnest, v), s.thickest = std::max(s.thickest, v);
            total += t->area[i];
            if (v < thinBelow) thin += t->area[i];
        }
    }
    s.thinShare = total > 0 ? thin / total : 0;
    return s;
}

}  // namespace dn
