// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44C: measure fields written as attributes (MeasureFields.h).
#include "core/nodes/MeasureFields.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <queue>
#include <thread>
#include <unordered_map>

#include "core/CurveMath.h"
#include "core/GeometryEval.h"
#include "core/Measure.h"
#include "core/Meshing.h"
#include "core/SurfaceTools.h"

namespace dn::nodes::measure {

using namespace dn::nodes::attr;

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();

// ---- welding

struct Welder {
    double tol;
    std::unordered_map<unsigned long long, int> at;
    TriMesh& m;
    Welder(TriMesh& mesh, double t) : tol(t > 0 ? t : 1e-12), m(mesh) {}
    int add(const ON_3dPoint& p)
    {
        const long long x = std::llround(p.x / tol), y = std::llround(p.y / tol), z = std::llround(p.z / tol);
        unsigned long long h = 1469598103934665603ull;
        for (long long q : {x, y, z}) h = (h ^ (unsigned long long)q) * 1099511628211ull;
        // collisions of the hash: compare the snapped coordinates of what is there
        for (unsigned long long k = h;; ++k) {
            const auto it = at.find(k);
            if (it == at.end()) {
                at.emplace(k, int(m.v.size()));
                m.v.push_back(p);
                return int(m.v.size() - 1);
            }
            const ON_3dPoint& o = m.v[size_t(it->second)];
            if (std::llround(o.x / tol) == x && std::llround(o.y / tol) == y && std::llround(o.z / tol) == z) return it->second;
        }
    }
};

double weldTolerance(const ON_Geometry& g)
{
    ON_BoundingBox box;
    g.GetBoundingBox(box);
    const double diag = box.IsValid() ? box.Diagonal().Length() : 1.0;
    return std::max(1e-12, diag * 1e-9);
}

void addTri(TriMesh& m, int a, int b, int c)
{
    if (a != b && b != c && a != c) m.t.push_back({a, b, c});
}

void addDisplay(TriMesh& m, Welder& w, const DisplayMesh& dm)
{
    std::vector<int> map(dm.vertices.size());
    for (size_t i = 0; i < dm.vertices.size(); ++i) map[i] = w.add(dm.vertices[i]);
    for (const auto& f : dm.faces) {
        addTri(m, map[size_t(f[0])], map[size_t(f[1])], map[size_t(f[2])]);
        if (f[2] != f[3]) addTri(m, map[size_t(f[0])], map[size_t(f[2])], map[size_t(f[3])]);
    }
}

void addGeometry(TriMesh& m, Welder& w, const GeomPtr& gp, std::vector<int>* vertexOf)
{
    const GeomPtr g = bareGeometry(gp);
    if (!g) return;
    if (const ON_Mesh* me = ON_Mesh::Cast(g.get())) {
        std::vector<int> map(size_t(me->VertexCount()));
        for (int i = 0; i < me->VertexCount(); ++i) map[size_t(i)] = w.add(me->Vertex(i));
        for (int f = 0; f < me->FaceCount(); ++f) {
            const ON_MeshFace& F = me->m_F[f];
            addTri(m, map[size_t(F.vi[0])], map[size_t(F.vi[1])], map[size_t(F.vi[2])]);
            if (F.IsQuad()) addTri(m, map[size_t(F.vi[0])], map[size_t(F.vi[2])], map[size_t(F.vi[3])]);
        }
        if (vertexOf) *vertexOf = std::move(map);
        return;
    }
    GeomPtr asBrep = g;
    if (const ON_Extrusion* e = ON_Extrusion::Cast(g.get())) asBrep.reset(e->BrepForm());
    else if (!ON_Brep::Cast(g.get()) && !ON_SubD::Cast(g.get()))
        if (const ON_Surface* s = ON_Surface::Cast(g.get())) asBrep.reset(s->BrepForm());
    if (!asBrep) return;
    if (!ON_Brep::Cast(asBrep.get()) && !ON_SubD::Cast(asBrep.get())) return;
    if (const auto dm = cachedMesh(asBrep)) addDisplay(m, w, *dm);
}

// ---- triangles

// Ericson, Real-Time Collision Detection 5.1.5: the closest point of triangle abc to p, with its barycentric weights.
ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c, double w[3])
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return w[0] = 1, w[1] = w[2] = 0, a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return w[1] = 1, w[0] = w[2] = 0, b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const double v = d1 / (d1 - d3);
        return w[0] = 1 - v, w[1] = v, w[2] = 0, a + v * ab;
    }
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return w[2] = 1, w[0] = w[1] = 0, c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const double t = d2 / (d2 - d6);
        return w[0] = 1 - t, w[2] = t, w[1] = 0, a + t * ac;
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const double t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return w[1] = 1 - t, w[2] = t, w[0] = 0, b + t * (c - b);
    }
    const double den = 1.0 / (va + vb + vc);
    const double v = vb * den, t = vc * den;
    w[0] = 1 - v - t, w[1] = v, w[2] = t;
    return a + ab * v + ac * t;
}

// Möller–Trumbore: s along the ray where it crosses triangle abc, or -1.
double rayTriangle(const ON_3dPoint& o, const ON_3dVector& d, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector e1 = b - a, e2 = c - a;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    if (std::abs(det) < 1e-300) return -1;
    const double inv = 1.0 / det;
    const ON_3dVector s = o - a;
    const double u = inv * (s * h);
    if (u < 0 || u > 1) return -1;
    const ON_3dVector q = ON_CrossProduct(s, e1);
    const double v = inv * (d * q);
    if (v < 0 || u + v > 1) return -1;
    return inv * (e2 * q);
}

bool rayBox(const ON_BoundingBox& b, const ON_3dPoint& o, const double inv[3], double tmin, double tmax)
{
    for (int k = 0; k < 3; ++k) {
        double t0 = (b.m_min[k] - o[k]) * inv[k], t1 = (b.m_max[k] - o[k]) * inv[k];
        if (std::isnan(t0) || std::isnan(t1)) {  // the ray runs in the slab's plane
            if (o[k] < b.m_min[k] || o[k] > b.m_max[k]) return false;
            continue;
        }
        if (t0 > t1) std::swap(t0, t1);
        tmin = std::max(tmin, t0), tmax = std::min(tmax, t1);
        if (tmin > tmax) return false;
    }
    return true;
}

double boxDistance2(const ON_BoundingBox& b, const ON_3dPoint& p)
{
    double s = 0;
    for (int k = 0; k < 3; ++k) {
        const double d = p[k] < b.m_min[k] ? b.m_min[k] - p[k] : p[k] > b.m_max[k] ? p[k] - b.m_max[k] : 0;
        s += d * d;
    }
    return s;
}

}  // namespace

// ================================================================ meshes

TriMesh trianglesOf(const GeomPtr& g, std::vector<int>* vertexOf)
{
    TriMesh m;
    if (!g) return m;
    Welder w(m, weldTolerance(*g));
    addGeometry(m, w, g, vertexOf);
    return m;
}

TriMesh trianglesOf(const std::vector<GeomPtr>& gs)
{
    TriMesh m;
    ON_BoundingBox box;
    for (const GeomPtr& g : gs)
        if (g) g->GetBoundingBox(box, true);
    Welder w(m, std::max(1e-12, (box.IsValid() ? box.Diagonal().Length() : 1.0) * 1e-9));
    for (const GeomPtr& g : gs) addGeometry(m, w, g, nullptr);
    return m;
}

namespace {

// Every edge of the triangles (smaller point first, as one number), sorted: an edge used twice appears twice.
std::vector<unsigned long long> sortedEdges(const TriMesh& m)
{
    std::vector<unsigned long long> e;
    e.reserve(m.t.size() * 3);
    for (const auto& t : m.t)
        for (int k = 0; k < 3; ++k) {
            const unsigned a = unsigned(t[size_t(k)]), b = unsigned(t[size_t((k + 1) % 3)]);
            e.push_back((unsigned long long)std::min(a, b) << 32 | std::max(a, b));
        }
    std::sort(e.begin(), e.end());
    return e;
}

}  // namespace

bool isClosed(const TriMesh& m)
{
    if (m.t.empty()) return false;
    const std::vector<unsigned long long> e = sortedEdges(m);
    for (size_t i = 0; i < e.size();) {
        size_t j = i;
        while (j < e.size() && e[j] == e[i]) ++j;
        if (j - i != 2) return false;
        i = j;
    }
    return true;
}

// ================================================================ the tree

RayTree::RayTree(TriMesh m) : m_m(std::move(m))
{
    m_order.resize(m_m.t.size());
    for (size_t i = 0; i < m_order.size(); ++i) m_order[i] = int(i);
    // each triangle's box and centre, once
    m_lo.resize(m_m.t.size() * 3), m_hi.resize(m_m.t.size() * 3), m_centre.resize(m_m.t.size() * 3);
    for (size_t i = 0; i < m_m.t.size(); ++i) {
        const ON_3dPoint &a = m_m.v[size_t(m_m.t[i][0])], &b = m_m.v[size_t(m_m.t[i][1])], &c = m_m.v[size_t(m_m.t[i][2])];
        for (int q = 0; q < 3; ++q) {
            m_lo[i * 3 + size_t(q)] = std::min({a[q], b[q], c[q]});
            m_hi[i * 3 + size_t(q)] = std::max({a[q], b[q], c[q]});
            m_centre[i * 3 + size_t(q)] = (a[q] + b[q] + c[q]) / 3.0;
        }
    }
    if (!m_m.t.empty()) {
        m_nodes.reserve(m_m.t.size() / 2 + 8);
        build(0, int(m_order.size()), 0);
        m_diag = m_nodes[0].box.Diagonal().Length();
    }
    std::vector<double>().swap(m_lo), std::vector<double>().swap(m_hi), std::vector<double>().swap(m_centre);
    m_closed = isClosed(m_m);
}

int RayTree::build(int first, int count, int depth)
{
    const int at = int(m_nodes.size());
    m_nodes.emplace_back();
    if (count <= 4 || depth > 60) {
        double lo[3] = {kInf, kInf, kInf}, hi[3] = {-kInf, -kInf, -kInf};
        for (int k = first; k < first + count; ++k) {
            const size_t t = size_t(m_order[size_t(k)]);
            for (size_t q = 0; q < 3; ++q) lo[q] = std::min(lo[q], m_lo[t * 3 + q]), hi[q] = std::max(hi[q], m_hi[t * 3 + q]);
        }
        Node& n = m_nodes[size_t(at)];
        n.box = ON_BoundingBox(ON_3dPoint(lo[0], lo[1], lo[2]), ON_3dPoint(hi[0], hi[1], hi[2]));
        n.first = first, n.count = count;
        return at;
    }
    double lo[3] = {kInf, kInf, kInf}, hi[3] = {-kInf, -kInf, -kInf};
    for (int k = first; k < first + count; ++k) {
        const size_t t = size_t(m_order[size_t(k)]);
        for (size_t q = 0; q < 3; ++q) lo[q] = std::min(lo[q], m_centre[t * 3 + q]), hi[q] = std::max(hi[q], m_centre[t * 3 + q]);
    }
    const double ex = hi[0] - lo[0], ey = hi[1] - lo[1], ez = hi[2] - lo[2];
    const size_t axis = ex >= ey && ex >= ez ? 0 : ey >= ez ? 1 : 2;
    const int half = count / 2;
    const double* c = m_centre.data();
    std::nth_element(m_order.begin() + first, m_order.begin() + first + half, m_order.begin() + first + count, [c, axis](int a, int b) {
        const double ca = c[size_t(a) * 3 + axis], cb = c[size_t(b) * 3 + axis];
        return ca < cb || (ca == cb && a < b);
    });
    const int l = build(first, half, depth + 1);
    const int r = build(first + half, count - half, depth + 1);
    ON_BoundingBox box = m_nodes[size_t(l)].box;
    box.Union(m_nodes[size_t(r)].box);
    Node& n = m_nodes[size_t(at)];
    n.box = box;
    n.left = l, n.right = r;
    return at;
}

double RayTree::closest(const ON_3dPoint& p, ON_3dPoint* at, int* tri, double* bary) const
{
    if (m_nodes.empty()) return kInf;
    double best2 = kInf;
    int bestT = -1;
    ON_3dPoint bestP;
    double bestW[3] = {0, 0, 0};
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        if (boxDistance2(n.box, p) >= best2) continue;
        if (n.left < 0) {
            for (int k = n.first; k < n.first + n.count; ++k) {
                const int ti = m_order[size_t(k)];
                const auto& t = m_m.t[size_t(ti)];
                double w[3];
                const ON_3dPoint q = closestOnTriangle(p, m_m.v[size_t(t[0])], m_m.v[size_t(t[1])], m_m.v[size_t(t[2])], w);
                const double d2 = (q - p) * (q - p);
                if (d2 < best2 || (d2 == best2 && ti < bestT)) best2 = d2, bestT = ti, bestP = q, bestW[0] = w[0], bestW[1] = w[1], bestW[2] = w[2];
            }
            continue;
        }
        const double dl = boxDistance2(m_nodes[size_t(n.left)].box, p), dr = boxDistance2(m_nodes[size_t(n.right)].box, p);
        if (sp + 2 > 128) continue;
        if (dl < dr) stack[sp++] = n.right, stack[sp++] = n.left;  // the nearer one first
        else stack[sp++] = n.left, stack[sp++] = n.right;
    }
    if (at) *at = bestP;
    if (tri) *tri = bestT;
    if (bary) bary[0] = bestW[0], bary[1] = bestW[1], bary[2] = bestW[2];
    return std::sqrt(best2);
}

double RayTree::hit(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax, int* tri, int facing) const
{
    if (m_nodes.empty()) return -1;
    const double inv[3] = {1.0 / d.x, 1.0 / d.y, 1.0 / d.z};
    double best = tmax;
    int bestT = -1;
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        if (!rayBox(n.box, o, inv, tmin, best)) continue;
        if (n.left < 0) {
            for (int k = n.first; k < n.first + n.count; ++k) {
                const int ti = m_order[size_t(k)];
                const auto& t = m_m.t[size_t(ti)];
                const double s = rayTriangle(o, d, m_m.v[size_t(t[0])], m_m.v[size_t(t[1])], m_m.v[size_t(t[2])]);
                if (!(s > tmin && (s < best || (s == best && ti < bestT)))) continue;
                if (facing != 0) {
                    const ON_3dVector n = ON_CrossProduct(m_m.v[size_t(t[1])] - m_m.v[size_t(t[0])], m_m.v[size_t(t[2])] - m_m.v[size_t(t[0])]);
                    if ((n * d) * facing <= 0) continue;
                }
                best = s, bestT = ti;
            }
            continue;
        }
        if (sp + 2 <= 128) stack[sp++] = n.left, stack[sp++] = n.right;
    }
    if (tri) *tri = bestT;
    return bestT >= 0 ? best : -1;
}

bool RayTree::blocked(const ON_3dPoint& o, const ON_3dVector& d, double tmin, double tmax) const
{
    if (m_nodes.empty()) return false;
    const double inv[3] = {1.0 / d.x, 1.0 / d.y, 1.0 / d.z};
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = m_nodes[size_t(stack[--sp])];
        if (!rayBox(n.box, o, inv, tmin, tmax)) continue;
        if (n.left < 0) {
            for (int k = n.first; k < n.first + n.count; ++k) {
                const auto& t = m_m.t[size_t(m_order[size_t(k)])];
                const double s = rayTriangle(o, d, m_m.v[size_t(t[0])], m_m.v[size_t(t[1])], m_m.v[size_t(t[2])]);
                if (s > tmin && s < tmax) return true;
            }
            continue;
        }
        if (sp + 2 <= 128) stack[sp++] = n.left, stack[sp++] = n.right;
    }
    return false;
}

bool RayTree::inside(const ON_3dPoint& p) const
{
    if (m_nodes.empty()) return false;
    // Five fixed directions off every axis and diagonal (a ray along a grid line can pass exactly through edges).
    static const ON_3dVector dirs[5] = {ON_3dVector(0.5361, 0.6247, 0.5677), ON_3dVector(-0.4313, 0.8129, 0.3914), ON_3dVector(0.2731, -0.5297, -0.8031),
                                        ON_3dVector(-0.7177, -0.1373, 0.6826), ON_3dVector(0.6119, -0.7403, 0.2783)};
    int votes = 0;
    for (const ON_3dVector& d0 : dirs) {
        ON_3dVector d = d0;
        d.Unitize();
        const double inv[3] = {1.0 / d.x, 1.0 / d.y, 1.0 / d.z};
        int crossings = 0;
        int stack[128];
        int sp = 0;
        stack[sp++] = 0;
        while (sp) {
            const Node& n = m_nodes[size_t(stack[--sp])];
            if (!rayBox(n.box, p, inv, 0, kInf)) continue;
            if (n.left < 0) {
                for (int k = n.first; k < n.first + n.count; ++k) {
                    const auto& t = m_m.t[size_t(m_order[size_t(k)])];
                    if (rayTriangle(p, d, m_m.v[size_t(t[0])], m_m.v[size_t(t[1])], m_m.v[size_t(t[2])]) > 0) ++crossings;
                }
                continue;
            }
            if (sp + 2 <= 128) stack[sp++] = n.left, stack[sp++] = n.right;
        }
        votes += crossings % 2;
    }
    return votes >= 3;
}

ON_3dVector RayTree::triangleNormal(int tri) const
{
    if (tri < 0 || size_t(tri) >= m_m.t.size()) return ON_3dVector::ZeroVector;
    const auto& t = m_m.t[size_t(tri)];
    ON_3dVector n = ON_CrossProduct(m_m.v[size_t(t[1])] - m_m.v[size_t(t[0])], m_m.v[size_t(t[2])] - m_m.v[size_t(t[0])]);
    n.Unitize();
    return n;
}

// ================================================================ running

void parallelFor(size_t n, int threads, const std::atomic<bool>* cancel, const std::function<void(size_t)>& f)
{
    int th = threads > 0 ? threads : int(std::max(1u, std::thread::hardware_concurrency()));
    th = int(std::min<size_t>(size_t(th), std::max<size_t>(1, n / 64)));
    const size_t chunk = std::max<size_t>(16, std::min<size_t>(4096, n / (size_t(th) * 16) + 1));
    std::atomic<size_t> next{0};
    auto work = [&] {
        while (!(cancel && cancel->load(std::memory_order_relaxed))) {
            const size_t a = next.fetch_add(chunk);
            if (a >= n) return;
            const size_t b = std::min(n, a + chunk);
            for (size_t i = a; i < b; ++i) f(i);
        }
    };
    if (th <= 1) return work();
    std::vector<std::thread> pool;
    for (int t = 0; t < th; ++t) pool.emplace_back(work);
    for (auto& t : pool) t.join();
}

void elementFrames(const GeomPtr& gp, Domain d, std::vector<ON_3dPoint>& pos, std::vector<ON_3dVector>& nrm, const RayTree* own)
{
    const GeomPtr g = bareGeometry(gp);
    pos = elementPositions(*g, d);
    nrm = elementNormals(*g, d);
    nrm.resize(pos.size(), ON_3dVector::ZeroVector);
    if (const ON_PointCloud* pc = ON_PointCloud::Cast(g.get()); pc && d == Domain::Point && pc->HasPointNormals())
        for (size_t i = 0; i < pos.size() && int(i) < pc->m_N.Count(); ++i) nrm[i] = ON_3dVector(pc->m_N[int(i)]);
    if (const ON_Point* pt = ON_Point::Cast(g.get()); pt && !pos.empty()) nrm[0] = ON_3dVector::ZeroVector;
    std::unique_ptr<RayTree> made;
    for (size_t i = 0; i < pos.size(); ++i) {
        if (nrm[i].Length() > 1e-12) {
            nrm[i].Unitize();
            continue;
        }
        if (!own) {
            if (made) own = made.get();
            else {
                made = std::make_unique<RayTree>(trianglesOf(g));
                own = made.get();
            }
        }
        if (own->empty()) break;
        int tri = -1;
        own->closest(pos[i], nullptr, &tri);
        nrm[i] = own->triangleNormal(tri);
    }
}

namespace {

// Values at the welded points of `m` read at each element: exactly at an ON_Mesh's own points, else from the nearest
// point of the triangles, weighted between its triangle's corners.
void sampleAtElements(const GeomPtr& g, Domain d, const RayTree& tree, const std::vector<int>& vertexOf, const std::vector<double>& atPoints,
                      std::vector<double>& out, const Common& c, double unreached = -1)
{
    const GeomPtr bare = bareGeometry(g);
    if (ON_Mesh::Cast(bare.get()) && d == Domain::Point && !vertexOf.empty()) {
        out.resize(vertexOf.size());
        for (size_t i = 0; i < out.size(); ++i) out[i] = atPoints[size_t(vertexOf[i])];
        return;
    }
    const std::vector<ON_3dPoint> pos = elementPositions(*bare, d);
    out.assign(pos.size(), unreached);
    const auto& T = tree.mesh().t;
    parallelFor(pos.size(), c.threads, c.cancel, [&](size_t i) {
        int tri = -1;
        double w[3];
        if (!std::isfinite(tree.closest(pos[i], nullptr, &tri, w)) || tri < 0) return;
        double s = 0;
        for (int k = 0; k < 3; ++k) {
            const double v = atPoints[size_t(T[size_t(tri)][size_t(k)])];
            if (!std::isfinite(v) || v < 0) {  // a corner not reached: the nearest corner that is
                s = -1;
                break;
            }
            s += w[k] * v;
        }
        if (s < 0) {
            double best = -1, bw = -1;
            for (int k = 0; k < 3; ++k) {
                const double v = atPoints[size_t(T[size_t(tri)][size_t(k)])];
                if (std::isfinite(v) && v >= 0 && w[k] > bw) bw = w[k], best = v;
            }
            s = best >= 0 ? best : unreached;
        }
        out[i] = s;
    });
}

bool needElements(const GeomPtr& g, Domain d, std::string& error)
{
    if (!g) return error = "no geometry", false;
    if (elementCount(*bareGeometry(g), d) == 0) return error = std::string("it has no ") + domainWord(d) + " elements", false;
    return true;
}

}  // namespace

// ================================================================ distance

bool distanceTo(const GeomPtr& g, Domain d, const std::vector<GeomPtr>& targets, bool signedInside, std::vector<double>& out,
                std::vector<ON_3dVector>* closest, std::string& error, const Common& c)
{
    if (!needElements(g, d, error)) return false;
    std::vector<GeomPtr> solids;
    std::vector<const ON_Curve*> curves;
    std::vector<ON_3dPoint> points;
    for (const GeomPtr& t0 : targets) {
        const GeomPtr t = bareGeometry(t0);
        if (!t) continue;
        if (ON_Mesh::Cast(t.get()) || ON_Brep::Cast(t.get()) || ON_SubD::Cast(t.get()) || ON_Extrusion::Cast(t.get()) || ON_Surface::Cast(t.get()))
            solids.push_back(t);
        else if (const ON_Curve* cv = ON_Curve::Cast(t.get())) curves.push_back(cv);
        else if (const ON_PointCloud* pc = ON_PointCloud::Cast(t.get()))
            for (int i = 0; i < pc->m_P.Count(); ++i) points.push_back(pc->m_P[i]);
        else if (const ON_Point* p = ON_Point::Cast(t.get())) points.push_back(p->point);
    }
    if (solids.empty() && curves.empty() && points.empty())
        return error = "Target takes meshes, surfaces, polysurfaces, SubDs, curves, points or point clouds", false;
    const RayTree tree(trianglesOf(solids));
    const NearestPoints near(points);
    const bool sign = signedInside && tree.closed();
    const std::vector<ON_3dPoint> pos = elementPositions(*bareGeometry(g), d);
    out.assign(pos.size(), 0);
    if (closest) closest->assign(pos.size(), ON_3dVector::ZeroVector);
    parallelFor(pos.size(), c.threads, c.cancel, [&](size_t i) {
        const ON_3dPoint& p = pos[i];
        double best = kInf;
        ON_3dPoint at = p;
        if (!tree.empty()) best = tree.closest(p, &at);
        for (const ON_Curve* cv : curves) {
            const ON_3dPoint q = cv->PointAt(dn::closestParameter(*cv, p));
            const double dd = q.DistanceTo(p);
            if (dd < best) best = dd, at = q;
        }
        if (near.size()) {
            const int k = near.nearest(p);
            const double dd = points[size_t(k)].DistanceTo(p);
            if (dd < best) best = dd, at = points[size_t(k)];
        }
        if (sign && !tree.empty() && tree.inside(p)) best = -best;
        out[i] = best;
        if (closest) (*closest)[i] = ON_3dVector(at);
    });
    if (c.cancel && c.cancel->load()) return error = "stopped", false;
    return true;
}

// ================================================================ geodesic (fast marching)

namespace {

// T at C from A and B known (a planar front from a virtual source on the far side of AB from C, as far from A and B as
// their values); infinite when the front from there does not cross the edge AB to reach C.
double frontUpdate(const ON_3dPoint& A, const ON_3dPoint& B, const ON_3dPoint& C, double ta, double tb)
{
    const ON_3dVector ab = B - A;
    const double c = ab.Length();
    if (c < 1e-300) return kInf;
    const ON_3dVector e1 = ab / c;
    const ON_3dVector ac = C - A;
    const double cx = ac * e1;
    const double cy = (ac - cx * e1).Length();
    if (cy < 1e-300) return kInf;
    const double sx = (ta * ta - tb * tb + c * c) / (2 * c);
    const double sy2 = ta * ta - sx * sx;
    if (sy2 < 0) return kInf;
    const double sy = -std::sqrt(sy2);
    const double xi = sx + (cx - sx) * (-sy) / (cy - sy);
    if (xi < -1e-12 * c || xi > c * (1 + 1e-12)) return kInf;
    return std::sqrt((cx - sx) * (cx - sx) + (cy - sy) * (cy - sy));
}

}  // namespace

bool geodesicFrom(const GeomPtr& g, Domain d, const std::vector<ON_3dPoint>& sources, const std::vector<unsigned char>* sourceFlags,
                  std::vector<double>& out, std::string& error, const Common& c)
{
    if (!needElements(g, d, error)) return false;
    std::vector<int> vertexOf;
    const RayTree tree(trianglesOf(g, &vertexOf));
    if (tree.empty()) return error = "the distance along a surface needs a mesh, SubD, surface or polysurface", false;
    const TriMesh& m = tree.mesh();
    const size_t nv = m.v.size();
    std::vector<std::vector<int>> trisOf(nv);
    for (size_t t = 0; t < m.t.size(); ++t)
        for (int k : m.t[t]) trisOf[size_t(k)].push_back(int(t));
    std::vector<double> T(nv, kInf);
    std::vector<unsigned char> done(nv, 0);
    using Item = std::pair<double, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> heap;
    auto seed = [&](int v, double t) {
        if (t < T[size_t(v)]) T[size_t(v)] = t, heap.push({t, v});
    };
    std::vector<ON_3dPoint> src = sources;
    if (sourceFlags) {
        const std::vector<ON_3dPoint> pos = elementPositions(*bareGeometry(g), d);
        for (size_t i = 0; i < pos.size() && i < sourceFlags->size(); ++i)
            if ((*sourceFlags)[i]) {
                if (ON_Mesh::Cast(bareGeometry(g).get()) && d == Domain::Point && i < vertexOf.size()) seed(vertexOf[i], 0);
                else src.push_back(pos[i]);
            }
    }
    for (const ON_3dPoint& s : src) {
        ON_3dPoint at;
        int tri = -1;
        tree.closest(s, &at, &tri);
        if (tri < 0) continue;
        for (int k : m.t[size_t(tri)]) seed(k, m.v[size_t(k)].DistanceTo(at));
    }
    if (heap.empty()) return error = "Sources gave no point (give points, or a group of the geometry's elements)", false;
    size_t rounds = 0;
    while (!heap.empty()) {
        const auto [t, v] = heap.top();
        heap.pop();
        if (done[size_t(v)] || t > T[size_t(v)]) continue;
        done[size_t(v)] = 1;
        if ((++rounds & 4095) == 0 && c.cancel && c.cancel->load()) return error = "stopped", false;
        for (int tri : trisOf[size_t(v)]) {
            const auto& F = m.t[size_t(tri)];
            for (int k = 0; k < 3; ++k) {
                const int cc = F[size_t(k)];
                if (cc == v || done[size_t(cc)]) continue;
                const int b = F[0] != v && F[0] != cc ? F[0] : F[1] != v && F[1] != cc ? F[1] : F[2];
                double cand = T[size_t(v)] + m.v[size_t(v)].DistanceTo(m.v[size_t(cc)]);
                if (done[size_t(b)]) {
                    const double u = frontUpdate(m.v[size_t(v)], m.v[size_t(b)], m.v[size_t(cc)], T[size_t(v)], T[size_t(b)]);
                    if (u >= std::max(T[size_t(v)], T[size_t(b)])) cand = std::min(cand, u);
                }
                if (cand < T[size_t(cc)]) T[size_t(cc)] = cand, heap.push({cand, cc});
            }
        }
    }
    for (double& x : T)
        if (!std::isfinite(x)) x = -1;
    sampleAtElements(g, d, tree, vertexOf, T, out, c);
    return true;
}

// ================================================================ thickness

bool thickness(const GeomPtr& g, Domain d, double maxDistance, std::vector<double>& out, std::string& error, const Common& c)
{
    if (!needElements(g, d, error)) return false;
    const RayTree tree(trianglesOf(g));
    if (tree.empty()) return error = "thickness needs a closed mesh, SubD or polysurface", false;
    std::vector<ON_3dPoint> pos;
    std::vector<ON_3dVector> nrm;
    elementFrames(g, d, pos, nrm, &tree);
    const double eps = std::max(1e-9, tree.diagonal() * 1e-7);
    const double far = maxDistance > 0 ? maxDistance : tree.diagonal() * 2 + 1;
    out.assign(pos.size(), -1);
    parallelFor(pos.size(), c.threads, c.cancel, [&](size_t i) {
        ON_3dVector n = nrm[i];
        if (n.Length() < 1e-12) return;
        // The inside of the far wall (its triangles face along the ray): the element's own face, met again just past
        // the start where a surface bulges off its display mesh, faces back and is passed.
        const ON_3dPoint o = pos[i];
        double s = tree.hit(o, -n, eps, far, nullptr, 1);
        if (s < 0) s = tree.hit(o, n, eps, far, nullptr, -1);  // normals turned in
        out[i] = s;
    });
    if (c.cancel && c.cancel->load()) return error = "stopped", false;
    return true;
}

// ================================================================ curvature

namespace {

void discreteCurvature(const TriMesh& m, std::vector<double>& H, std::vector<double>& K)
{
    const size_t nv = m.v.size();
    std::vector<double> area(nv, 0), angle(nv, 0);
    std::vector<ON_3dVector> lap(nv, ON_3dVector::ZeroVector), vn(nv, ON_3dVector::ZeroVector);
    for (const auto& t : m.t) {
        const ON_3dPoint* p[3] = {&m.v[size_t(t[0])], &m.v[size_t(t[1])], &m.v[size_t(t[2])]};
        const ON_3dVector fn = ON_CrossProduct(*p[1] - *p[0], *p[2] - *p[0]);
        const double A = fn.Length() / 2;
        if (A < 1e-300) continue;
        double ang[3], cot[3];
        for (int k = 0; k < 3; ++k) {
            const ON_3dVector u = *p[(k + 1) % 3] - *p[k], w = *p[(k + 2) % 3] - *p[k];
            const double cr = ON_CrossProduct(u, w).Length();
            ang[k] = std::atan2(cr, u * w);
            cot[k] = (u * w) / std::max(cr, 1e-300);
        }
        for (int k = 0; k < 3; ++k) {
            const int i = t[size_t(k)];
            angle[size_t(i)] += ang[k];
            vn[size_t(i)] += fn * (ang[k] / (2 * A));  // angle-weighted normal
            // the edges at corner k: to j = k+1 (opposite corner k+2) and to l = k+2 (opposite corner k+1)
            const int j = (k + 1) % 3, l = (k + 2) % 3;
            lap[size_t(i)] += cot[l] * (*p[k] - *p[j]) + cot[j] * (*p[k] - *p[l]);
            // mixed area (Meyer et al.)
            if (ang[0] > ON_PI / 2 || ang[1] > ON_PI / 2 || ang[2] > ON_PI / 2) area[size_t(i)] += ang[k] > ON_PI / 2 ? A / 2 : A / 4;
            else area[size_t(i)] += ((*p[k] - *p[j]).LengthSquared() * cot[l] + (*p[k] - *p[l]).LengthSquared() * cot[j]) / 8;
        }
    }
    std::vector<unsigned char> boundary(nv, 0);
    const std::vector<unsigned long long> edges = sortedEdges(m);
    for (size_t i = 0; i < edges.size();) {
        size_t j = i;
        while (j < edges.size() && edges[j] == edges[i]) ++j;
        if (j - i == 1) boundary[size_t(edges[i] >> 32)] = boundary[size_t(edges[i] & 0xffffffffull)] = 1;
        i = j;
    }
    H.assign(nv, 0), K.assign(nv, 0);
    for (size_t i = 0; i < nv; ++i) {
        if (area[i] <= 0) continue;
        K[i] = ((boundary[i] ? ON_PI : 2 * ON_PI) - angle[i]) / area[i];
        const ON_3dVector hn = lap[i] / (2 * area[i]);
        const double h = hn.Length() / 2;
        H[i] = hn * vn[i] >= 0 ? h : -h;
    }
}

}  // namespace

bool curvature(const GeomPtr& gp, Domain d, Curvature& out, std::string& error, const Common& c)
{
    if (!needElements(gp, d, error)) return false;
    const GeomPtr g = bareGeometry(gp);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* brep = ON_Brep::Cast(g.get());
    if (!brep) {
        if (const ON_Extrusion* e = ON_Extrusion::Cast(g.get())) holder.reset(e->BrepForm());
        else if (const ON_Surface* s = ON_Surface::Cast(g.get())) holder.reset(s->BrepForm());
        brep = holder.get();
    }
    const std::vector<ON_3dPoint> pos = elementPositions(*g, d);
    const size_t n = pos.size();
    out.mean.assign(n, 0), out.gauss.assign(n, 0), out.kmax.assign(n, 0), out.kmin.assign(n, 0);
    auto principal = [&](size_t i, double h, double k) {
        const double r = std::sqrt(std::max(0.0, h * h - k));
        out.mean[i] = h, out.gauss[i] = k, out.kmax[i] = h + r, out.kmin[i] = h - r;
    };
    if (brep && brep->m_F.Count() > 0) {
        // Exact: at the nearest point of the element's face (a face's own; else the nearest of all faces).
        parallelFor(n, c.threads, c.cancel, [&](size_t i) {
            const ON_3dPoint& p = pos[i];
            int f0 = 0, f1 = brep->m_F.Count();
            if (d == Domain::Face) f0 = int(i), f1 = int(i) + 1;
            double bestD = kInf, bu = 0, bv = 0;
            int bf = -1;
            for (int f = f0; f < f1; ++f) {
                const ON_Surface* s = brep->m_F[f].SurfaceOf();
                if (!s) continue;
                double u = 0, v = 0;
                const double dd = nearestOnSurface(*s, p, u, v);
                if (dd < bestD) bestD = dd, bu = u, bv = v, bf = f;
            }
            if (bf < 0) return;
            const ON_Surface& s = *brep->m_F[bf].SurfaceOf();
            ON_3dPoint P;
            ON_3dVector Ds, Dt, Dss, Dst, Dtt, N, K1, K2;
            double gk = 0, mk = 0, k1 = 0, k2 = 0;
            // At a point a side collapses to (a sphere's pole) the derivatives say nothing: step a little inside.
            const ON_Interval du = s.Domain(0), dv = s.Domain(1);
            bool got = false;
            for (int step = 0; step < 6 && !got; ++step) {
                const double f = step == 0 ? 0 : 1e-7 * std::pow(10.0, step);
                const double u = bu + (du.Mid() - bu) * f, v = bv + (dv.Mid() - bv) * f;
                got = s.Ev2Der(u, v, P, Ds, Dt, Dss, Dst, Dtt) && ON_CrossProduct(Ds, Dt).Length() > 1e-12 * (Ds.Length() * Dt.Length() + 1e-300) &&
                      ON_EvNormal(0, Ds, Dt, Dss, Dst, Dtt, N) && ON_EvPrincipalCurvatures(Ds, Dt, Dss, Dst, Dtt, N, &gk, &mk, &k1, &k2, K1, K2);
            }
            if (!got) return;
            // openNURBS: positive where the surface bends towards its normal; ours: positive on a sphere whose normal
            // points out (the face's own way, m_bRev applied).
            const double sgn = brep->m_F[bf].m_bRev ? 1.0 : -1.0;
            principal(i, sgn * mk, gk);
        });
    } else {
        std::vector<int> vertexOf;
        const RayTree tree(trianglesOf(g, &vertexOf));
        if (tree.empty()) return error = "curvature needs a mesh, SubD, surface or polysurface", false;
        std::vector<double> H, K;
        discreteCurvature(tree.mesh(), H, K);
        // A mesh's own points read exactly; other elements between the corners of the nearest triangle.
        std::vector<double> h, k;
        const RayTree& t = tree;
        auto sample = [&](const std::vector<double>& at, std::vector<double>& o) {
            const GeomPtr bare = g;
            if (ON_Mesh::Cast(bare.get()) && d == Domain::Point) {
                o.resize(vertexOf.size());
                for (size_t i = 0; i < o.size(); ++i) o[i] = at[size_t(vertexOf[i])];
                return;
            }
            o.assign(n, 0);
            const auto& T = t.mesh().t;
            parallelFor(n, c.threads, c.cancel, [&](size_t i) {
                int tri = -1;
                double w[3];
                t.closest(pos[i], nullptr, &tri, w);
                if (tri < 0) return;
                o[i] = w[0] * at[size_t(T[size_t(tri)][0])] + w[1] * at[size_t(T[size_t(tri)][1])] + w[2] * at[size_t(T[size_t(tri)][2])];
            });
        };
        sample(H, h);
        sample(K, k);
        for (size_t i = 0; i < n && i < h.size(); ++i) principal(i, h[i], k[i]);
    }
    if (c.cancel && c.cancel->load()) return error = "stopped", false;
    return true;
}

// ================================================================ visibility

bool visibility(const GeomPtr& g, Domain d, const std::vector<ON_3dPoint>& viewpoints, const std::vector<GeomPtr>& obstacles, bool selfBlocks,
                bool facingOnly, double maxDistance, std::vector<long long>& count, std::vector<double>& fraction, std::string& error,
                const Common& c)
{
    if (!needElements(g, d, error)) return false;
    if (viewpoints.empty()) return error = "Viewpoints is empty", false;
    std::vector<GeomPtr> block = obstacles;
    if (selfBlocks) block.push_back(g);
    const RayTree tree(trianglesOf(block));
    std::vector<ON_3dPoint> pos;
    std::vector<ON_3dVector> nrm;
    elementFrames(g, d, pos, nrm);
    ON_BoundingBox box;
    bareGeometry(g)->GetBoundingBox(box);
    for (const ON_3dPoint& v : viewpoints) box.Set(v, true);
    const double eps = std::max(1e-9, (box.IsValid() ? box.Diagonal().Length() : 1.0) * 1e-6);
    // Start off the surface by more than its display mesh may lie off it (a mesh is its own: no more than eps).
    const GeomPtr bare = bareGeometry(g);
    const bool exact = ON_Mesh::Cast(bare.get()) || ON_PointCloud::Cast(bare.get()) || ON_Point::Cast(bare.get());
    const double lift = exact ? eps * 4 : std::max(eps * 4, 2 * displaySettings(*bare).maxDeviation);
    count.assign(pos.size(), 0);
    fraction.assign(pos.size(), 0);
    parallelFor(pos.size(), c.threads, c.cancel, [&](size_t i) {
        long long seen = 0;
        const ON_3dVector& n = nrm[i];
        const bool hasN = n.Length() > 0.5;
        // start just off the surface, on its front
        const ON_3dPoint from = hasN ? pos[i] + n * lift : pos[i];
        for (const ON_3dPoint& v : viewpoints) {
            ON_3dVector dir = v - from;
            const double len = dir.Length();
            if (len < 1e-300) {
                ++seen;
                continue;
            }
            if (maxDistance > 0 && len > maxDistance) continue;
            dir = dir / len;
            if (facingOnly && hasN && dir * n <= 0) continue;
            if (!tree.blocked(from, dir, eps, len - eps)) ++seen;
        }
        count[i] = seen;
        fraction[i] = double(seen) / double(viewpoints.size());
    });
    if (c.cancel && c.cancel->load()) return error = "stopped", false;
    return true;
}

// ================================================================ facing

bool facing(const GeomPtr& g, Domain d, const ON_3dVector& direction, const ON_3dPoint& target, bool towardsPoint, std::vector<double>& out,
            std::string& error, const Common& c)
{
    if (!needElements(g, d, error)) return false;
    ON_3dVector way = direction;
    if (!towardsPoint && !way.Unitize()) return error = "the direction has no length", false;
    std::vector<ON_3dPoint> pos;
    std::vector<ON_3dVector> nrm;
    elementFrames(g, d, pos, nrm);
    out.assign(pos.size(), 0);
    parallelFor(pos.size(), c.threads, c.cancel, [&](size_t i) {
        ON_3dVector w = way;
        if (towardsPoint) {
            w = target - pos[i];
            if (!w.Unitize()) return;
        }
        out[i] = std::clamp(nrm[i] * w, -1.0, 1.0);
    });
    return true;
}

// ================================================================ sizes

bool sizes(const GeomPtr& gp, Domain d, std::vector<double>& out, std::string& error)
{
    if (!needElements(gp, d, error)) return false;
    const GeomPtr g = bareGeometry(gp);
    const size_t n = elementCount(*g, d);
    out.assign(n, 0);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* brep = ON_Brep::Cast(g.get());
    if (!brep) {
        if (const ON_Extrusion* e = ON_Extrusion::Cast(g.get())) holder.reset(e->BrepForm());
        else if (!ON_Curve::Cast(g.get()))
            if (const ON_Surface* s = ON_Surface::Cast(g.get())) holder.reset(s->BrepForm());
        brep = holder.get();
    }
    auto faceArea = [&](int f) {
        std::unique_ptr<ON_Brep> one(brep->DuplicateFace(f, false));
        return one ? dn::brepArea(*one).value : 0.0;
    };
    if (const ON_Curve* cv = ON_Curve::Cast(g.get())) {
        if (d == Domain::Detail) {
            out[0] = dn::geval::curveLength(*cv);
        }
        return true;
    }
    if (brep && (d == Domain::Face || d == Domain::Detail)) {
        double total = 0;
        for (int f = 0; f < brep->m_F.Count(); ++f) {
            const double a = faceArea(f);
            if (d == Domain::Face && size_t(f) < n) out[size_t(f)] = a;
            total += a;
        }
        if (d == Domain::Detail) out[0] = total;
        return true;
    }
    if (brep && d == Domain::Edge) {
        for (int e = 0; e < brep->m_E.Count() && size_t(e) < n; ++e) {
            out[size_t(e)] = dn::geval::curveLength(brep->m_E[e]);
        }
        return true;
    }
    // Meshes, SubD control nets and a brep's points and corners: by the polygons of the elements.
    const std::vector<ON_3dPoint> pts = elementPositions(*g, Domain::Point);
    const std::vector<std::vector<int>> faces = elementPoints(*g, Domain::Face);
    auto polyArea = [&](const std::vector<int>& F) {
        ON_3dVector s(0, 0, 0);
        for (size_t k = 1; k + 1 < F.size(); ++k) s += ON_CrossProduct(pts[size_t(F[k])] - pts[size_t(F[0])], pts[size_t(F[k + 1])] - pts[size_t(F[0])]);
        return s.Length() / 2;
    };
    switch (d) {
    case Domain::Face:
        for (size_t f = 0; f < faces.size() && f < n; ++f) out[f] = polyArea(faces[f]);
        break;
    case Domain::Detail:
        for (const auto& F : faces) out[0] += polyArea(F);
        break;
    case Domain::Point:
        for (const auto& F : faces) {
            const double a = polyArea(F) / double(std::max<size_t>(1, F.size()));
            for (int p : F)
                if (size_t(p) < n) out[size_t(p)] += a;
        }
        break;
    case Domain::Vertex: {
        size_t k = 0;
        for (const auto& F : faces) {
            const double a = polyArea(F) / double(std::max<size_t>(1, F.size()));
            for (size_t q = 0; q < F.size() && k < n; ++q) out[k++] = a;
        }
        break;
    }
    case Domain::Edge: {
        const auto ep = elementPoints(*g, Domain::Edge);
        for (size_t e = 0; e < ep.size() && e < n; ++e)
            if (ep[e].size() == 2) out[e] = pts[size_t(ep[e][0])].DistanceTo(pts[size_t(ep[e][1])]);
        break;
    }
    }
    return true;
}

}  // namespace dn::nodes::measure
