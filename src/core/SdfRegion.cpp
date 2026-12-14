// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 54B: SdfRegion (see SdfRegion.h).

#include "core/SdfRegion.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/Document.h"
#include "core/Fields.h"
#include "core/MeshHoles.h"  // card SDFR-2: gaps left at creases filled
#include "core/Meshing.h"
#include "core/Modifiers.h"
#include "core/QuadRemesh.h"
#include "core/SdfExact.h"

namespace dn {

namespace {

using Clock = std::chrono::steady_clock;
using Tri = std::array<int, 3>;

double since(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

void parallelFor(size_t n, const std::function<void(size_t)>& work)
{
    const size_t threads = std::max<size_t>(1, std::min<size_t>(std::thread::hardware_concurrency(), n / 64 + 1));
    if (threads <= 1) {
        for (size_t i = 0; i < n; ++i) work(i);
        return;
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (size_t k = 0; k < threads; ++k)
        pool.emplace_back([&] {
            for (size_t i; (i = next.fetch_add(64)) < n;)
                for (size_t j = i; j < std::min(n, i + 64); ++j) work(j);
        });
    for (auto& t : pool) t.join();
}

// The polynomial smooth operations of the SDF trees (core/Sdf.cpp), exactly min / max where |a - b| >= k.
double smin(double a, double b, double k)
{
    if (!(k > 0)) return std::min(a, b);
    const double h = std::max(k - std::abs(a - b), 0.0) / k;
    return std::min(a, b) - h * h * k * 0.25;
}
double opValue(SdfOp op, double a, double b, double k)
{
    switch (op) {
    case SdfOp::Subtract: return -smin(-a, b, k);
    case SdfOp::Intersect: return -smin(-a, -b, k);
    default: return smin(a, b, k);
    }
}

// The part in the model's space, as one tree.
SdfTree partInModel(const SdfObject& part)
{
    SdfTree t;
    t.resolution = part.tree.resolution;
    SdfNode n = part.tree.root;
    n.xform = part.toWorld * n.xform;
    n.op = SdfOp::Union;
    n.blend = 0;
    t.root.children.push_back(std::move(n));
    return t;
}

// What the region and the part give at a place.
struct Region {
    const SdfField* part = nullptr;
    const FieldDef* mask = nullptr;
    SdfOp op = SdfOp::Union;
    double k = 0, depth = 1;
    double weight(const ON_3dPoint& p) const { return mask ? std::clamp(fieldValue(*mask, p), 0.0, 1.0) : 1.0; }
    // Whether the part can change the surface near p (within the depth along the normal).
    bool reaches(const ON_3dPoint& p) const
    {
        if (weight(p) <= 0) return false;
        if (op == SdfOp::Intersect) return true;
        return std::abs(part->distance(p)) <= 2 * depth + k;
    }
    // Whether the part may change any point of the triangle (the distance is 1-Lipschitz: its middle's distance less the
    // triangle's reach from its middle). The mask is not looked at here (a conservative answer).
    bool nearTriangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c) const
    {
        if (op == SdfOp::Intersect) return true;
        const ON_3dPoint m = (a + b + c) / 3.0;
        const double R = std::max({m.DistanceTo(a), m.DistanceTo(b), m.DistanceTo(c)});
        return std::abs(part->distance(m)) - R <= 2 * depth + k;
    }
    // f along the normal: the surface's own distance there taken as t (exact for a plane, close for a curved surface
    // within the depth).
    double along(const ON_3dPoint& p0, const ON_3dVector& n, double t) const
    {
        const ON_3dPoint p = p0 + t * n;
        const double w = weight(p);
        if (w <= 0) return t;
        return t + w * (opValue(op, t, part->distance(p), k) - t);
    }
    struct Root {
        int count = 0;
        double t = 0, g = 0;
    };
    Root root(const ON_3dPoint& p0, const ON_3dVector& n, double step) const
    {
        Root r;
        const int N = std::clamp(int(std::ceil(2 * depth / step)), 8, 400);
        double best = 1e300;
        double t0 = -depth, g0 = along(p0, n, t0);
        for (int i = 1; i <= N; ++i) {
            const double t1 = -depth + 2 * depth * i / N, g1 = along(p0, n, t1);
            if ((g0 < 0) != (g1 < 0)) {
                ++r.count;
                double lo = t0, hi = t1, glo = g0;
                for (int it = 0; it < 60 && hi - lo > 1e-13 * depth; ++it) {
                    const double mid = 0.5 * (lo + hi), gm = along(p0, n, mid);
                    if ((gm < 0) == (glo < 0)) lo = mid, glo = gm;
                    else hi = mid;
                }
                const double t = 0.5 * (lo + hi);
                if (std::abs(t) < best) best = std::abs(t), r.t = t, r.g = std::abs(along(p0, n, t));
            }
            t0 = t1, g0 = g1;
        }
        return r;
    }
};

// A mesh as points welded by place (exact coordinates) and triangles.
struct Welded {
    std::vector<ON_3dPoint> P;
    std::vector<Tri> T;
};
Welded weld(const ON_Mesh& m)
{
    Welded w;
    std::map<std::array<double, 3>, int> at;
    std::vector<int> id(size_t(m.VertexCount()));
    for (int v = 0; v < m.VertexCount(); ++v) {
        const ON_3dPoint p = m.Vertex(v);
        auto [it, fresh] = at.emplace(std::array<double, 3>{p.x, p.y, p.z}, int(w.P.size()));
        if (fresh) w.P.push_back(p);
        id[size_t(v)] = it->second;
    }
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& mf = m.m_F[f];
        const Tri a{id[size_t(mf.vi[0])], id[size_t(mf.vi[1])], id[size_t(mf.vi[2])]};
        if (a[0] != a[1] && a[1] != a[2] && a[0] != a[2]) w.T.push_back(a);
        if (mf.IsQuad()) {
            const Tri b{id[size_t(mf.vi[0])], id[size_t(mf.vi[2])], id[size_t(mf.vi[3])]};
            if (b[0] != b[1] && b[1] != b[2] && b[0] != b[2]) w.T.push_back(b);
        }
    }
    return w;
}

// One round of splitting, longest first, the edges longer than `len` of triangles the part may change (each triangle
// split once a round; both triangles of an edge split together, so the mesh stays conforming). False when nothing was
// split.
bool splitRound(Welded& w, std::vector<char>& reach, double len, const Region& rg, size_t maxTriangles)
{
    std::vector<char> near(w.T.size());
    parallelFor(w.T.size(), [&](size_t t) {
        near[t] = rg.nearTriangle(w.P[size_t(w.T[t][0])], w.P[size_t(w.T[t][1])], w.P[size_t(w.T[t][2])]) ? 1 : 0;
    });
    std::unordered_map<std::uint64_t, std::vector<int>> tris;
    std::vector<std::pair<double, std::uint64_t>> todo;
    const double len2 = len * len;
    auto key = [](int a, int b) { return (std::uint64_t(std::uint32_t(std::min(a, b))) << 32) | std::uint32_t(std::max(a, b)); };
    for (size_t t = 0; t < w.T.size(); ++t)
        for (int e = 0; e < 3; ++e) {
            const int a = w.T[t][size_t(e)], b = w.T[t][size_t((e + 1) % 3)];
            auto& v = tris[key(a, b)];
            v.push_back(int(t));
            if (near[t]) {
                const double d2 = w.P[size_t(a)].DistanceToSquared(w.P[size_t(b)]);
                if (d2 > len2) todo.emplace_back(d2, key(a, b));
            }
        }
    if (todo.empty()) return false;
    std::sort(todo.begin(), todo.end(), [](const auto& x, const auto& y) { return x.first > y.first || (x.first == y.first && x.second < y.second); });
    todo.erase(std::unique(todo.begin(), todo.end(), [](const auto& x, const auto& y) { return x.second == y.second; }), todo.end());
    std::vector<char> used(w.T.size(), 0);
    int made = 0;
    for (const auto& [d2, k] : todo) {
        (void)d2;
        if (w.T.size() >= maxTriangles) break;
        const auto& ts = tris[k];
        bool free = true;
        for (int t : ts) free = free && !used[size_t(t)];
        if (!free) continue;
        const int a = int(k >> 32), b = int(k & 0xffffffffu);
        const ON_3dPoint m = 0.5 * (w.P[size_t(a)] + w.P[size_t(b)]);
        const int mi = int(w.P.size());
        w.P.push_back(m);
        reach.push_back(rg.reaches(m) ? 1 : 0);
        for (int t : ts) {
            Tri& tr = w.T[size_t(t)];
            int j = 0;
            while (j < 3 && !((tr[size_t(j)] == a && tr[size_t((j + 1) % 3)] == b) || (tr[size_t(j)] == b && tr[size_t((j + 1) % 3)] == a))) ++j;
            if (j == 3) continue;
            const int u = tr[size_t(j)], v = tr[size_t((j + 1) % 3)], c = tr[size_t((j + 2) % 3)];
            tr = {u, mi, c};
            w.T.push_back({mi, v, c});
            used[size_t(t)] = 1;
            used.push_back(1);
        }
        ++made;
    }
    return made > 0;
}

std::vector<ON_3dVector> vertexNormals(const Welded& w)
{
    std::vector<ON_3dVector> n(w.P.size(), ON_3dVector::ZeroVector);
    for (const Tri& t : w.T) {
        const ON_3dVector c = ON_CrossProduct(w.P[size_t(t[1])] - w.P[size_t(t[0])], w.P[size_t(t[2])] - w.P[size_t(t[0])]);
        for (int k : t) n[size_t(k)] += c;
    }
    for (auto& v : n) v.Unitize();
    return n;
}

// The welded mesh as an ON_Mesh, points split where faces meet at more than 30 degrees (creases stay sharp).
ON_Mesh toMesh(const Welded& w)
{
    std::vector<ON_3dVector> fn(w.T.size());
    std::vector<std::vector<int>> around(w.P.size());
    for (size_t t = 0; t < w.T.size(); ++t) {
        fn[t] = ON_CrossProduct(w.P[size_t(w.T[t][1])] - w.P[size_t(w.T[t][0])], w.P[size_t(w.T[t][2])] - w.P[size_t(w.T[t][0])]);
        for (int k : w.T[t]) around[size_t(k)].push_back(int(t));
    }
    const double cosLimit = std::cos(30.0 * ON_PI / 180.0);
    ON_Mesh m(int(w.T.size()), int(w.P.size()), true, false);
    std::map<std::pair<int, std::array<long long, 3>>, int> made;
    std::vector<std::array<int, 3>> faces(w.T.size());
    for (size_t t = 0; t < w.T.size(); ++t) {
        ON_3dVector ft = fn[t];
        ft.Unitize();
        for (int c = 0; c < 3; ++c) {
            const int v = w.T[t][size_t(c)];
            ON_3dVector s = ON_3dVector::ZeroVector;
            for (int o : around[size_t(v)]) {
                ON_3dVector fo = fn[size_t(o)];
                ON_3dVector u = fo;
                if (u.Unitize() && ON_DotProduct(u, ft) >= cosLimit) s += fo;
            }
            if (!s.Unitize()) s = ft;
            const std::array<long long, 3> q{std::llround(s.x * 1e4), std::llround(s.y * 1e4), std::llround(s.z * 1e4)};
            auto [it, fresh] = made.emplace(std::make_pair(v, q), m.VertexCount());
            if (fresh) {
                m.SetVertex(m.VertexCount(), w.P[size_t(v)]);
                m.SetVertexNormal(m.VertexCount() - 1, s);
            }
            faces[t][size_t(c)] = it->second;
        }
    }
    for (size_t t = 0; t < faces.size(); ++t) m.SetTriangle(int(t), faces[t][0], faces[t][1], faces[t][2]);
    m.ComputeFaceNormals();
    return m;
}

// ---- Displace on a mesh
bool displaceMesh(const ON_Mesh& in, const Region& rg, double h, SdfRegionResult& r)
{
    Welded w = weld(in);
    if (w.T.empty()) return r.why = "the object has no faces", false;
    const size_t baseCount = w.P.size();
    std::vector<char> reach(w.P.size());
    parallelFor(w.P.size(), [&](size_t i) { reach[i] = rg.reaches(w.P[i]) ? 1 : 0; });
    const size_t maxTriangles = std::max<size_t>(4'000'000, w.T.size() * 2);
    for (int round = 0; round < 24 && splitRound(w, reach, h, rg, maxTriangles); ++round) {}
    const std::vector<ON_3dVector> N = vertexNormals(w);
    std::vector<Region::Root> roots(w.P.size());
    std::vector<size_t> idx;
    for (size_t i = 0; i < w.P.size(); ++i)
        if (reach[i]) idx.push_back(i);
    r.regionPoints = int(idx.size());
    parallelFor(idx.size(), [&](size_t k) {
        const size_t i = idx[k];
        roots[i] = rg.root(w.P[i], N[i], std::min(0.5 * h, rg.depth / 16));
    });
    int none = 0, many = 0;
    for (size_t i : idx) none += roots[i].count == 0, many += roots[i].count > 1;
    if (none || many) {
        r.why = many ? std::to_string(many) + " point(s) have more than one root along their normal within MaxDepth (the shape changes topology there)"
                     : std::to_string(none) + " point(s) have no root along their normal within MaxDepth (the part reaches further)";
        return false;
    }
    for (size_t i : idx) {
        if (roots[i].t == 0) continue;
        w.P[i] = w.P[i] + roots[i].t * N[i];
        ++r.moved;
        r.deviation = std::max(r.deviation, roots[i].g);
    }
    (void)baseCount;
    r.geometry = std::make_unique<ON_Mesh>(toMesh(w));
    return true;
}

// ---- Displace on one NURBS surface
std::unique_ptr<ON_NurbsSurface> displaceSurface(const ON_Surface& srf, bool reversed, const Region& rg, double h, SdfRegionResult& r)
{
    auto ns = std::make_unique<ON_NurbsSurface>();
    if (!srf.GetNurbForm(*ns)) return r.why = "the surface has no NURBS form", nullptr;
    // A flat (degree 1) surface raised to cubic first (the same shape), so the displaced region comes out smooth.
    for (int dir = 0; dir < 2; ++dir)
        if (ns->Degree(dir) < 3) ns->IncreaseDegree(dir, 3);
    const ON_Interval du = ns->Domain(0), dv = ns->Domain(1);
    // Where the part reaches, sampled over the domain.
    const int S = 64;
    double ua = 1e300, ub = -1e300, va = 1e300, vb = -1e300;
    for (int i = 0; i <= S; ++i)
        for (int j = 0; j <= S; ++j) {
            const double u = du.ParameterAt(double(i) / S), v = dv.ParameterAt(double(j) / S);
            if (rg.reaches(ns->PointAt(u, v))) ua = std::min(ua, u), ub = std::max(ub, u), va = std::min(va, v), vb = std::max(vb, v);
        }
    if (ua > ub) {  // nothing reached: the surface as it is
        r.geometry.reset();
        return ns;
    }
    ua = std::max(du.Min(), ua - du.Length() / S), ub = std::min(du.Max(), ub + du.Length() / S);
    va = std::max(dv.Min(), va - dv.Length() / S), vb = std::min(dv.Max(), vb + dv.Length() / S);
    // Knots put in so the region's spans are about h long.
    auto insert = [&](int dir, double a, double b) {
        const double vm = dir == 0 ? 0.5 * (va + vb) : 0.5 * (ua + ub);
        double len = 0;
        ON_3dPoint prev = dir == 0 ? ns->PointAt(a, vm) : ns->PointAt(vm, a);
        for (int i = 1; i <= 32; ++i) {
            const double t = a + (b - a) * i / 32;
            const ON_3dPoint p = dir == 0 ? ns->PointAt(t, vm) : ns->PointAt(vm, t);
            len += p.DistanceTo(prev);
            prev = p;
        }
        const int n = std::clamp(int(std::ceil(len / h)), 1, 400);
        const double span = (dir == 0 ? du : dv).Length();
        for (int i = 1; i < n; ++i) {
            const double t = a + (b - a) * i / n;
            bool near = false;
            for (int k = 0; k < ns->KnotCount(dir) && !near; ++k) near = std::abs(ns->Knot(dir, k) - t) < 1e-9 * span;
            if (!near) ns->InsertKnot(dir, t, 1);
        }
    };
    insert(0, ua, ub);
    insert(1, va, vb);
    // Each control point whose Greville point the part reaches: the root along the normal there.
    struct Move {
        int i, j;
        double u, v;
        ON_3dPoint target;
    };
    std::vector<Move> moves;
    std::vector<std::pair<int, int>> ij;
    for (int i = 0; i < ns->CVCount(0); ++i)
        for (int j = 0; j < ns->CVCount(1); ++j) ij.emplace_back(i, j);
    std::vector<Region::Root> roots(ij.size());
    std::vector<char> hit(ij.size(), 0);
    std::vector<ON_3dPoint> at(ij.size());
    std::vector<ON_3dVector> nor(ij.size());
    parallelFor(ij.size(), [&](size_t k) {
        const double u = ns->GrevilleAbcissa(0, ij[k].first), v = ns->GrevilleAbcissa(1, ij[k].second);
        at[k] = ns->PointAt(u, v);
        if (!rg.reaches(at[k])) return;
        ON_3dVector n = ns->NormalAt(u, v);
        if (reversed) n = -n;
        nor[k] = n;
        hit[k] = 1;
        roots[k] = rg.root(at[k], n, std::min(0.5 * h, rg.depth / 16));
    });
    int none = 0, many = 0;
    for (size_t k = 0; k < ij.size(); ++k)
        if (hit[k]) {
            ++r.regionPoints;
            none += roots[k].count == 0, many += roots[k].count > 1;
            if (roots[k].count == 1 && roots[k].t != 0)
                moves.push_back({ij[k].first, ij[k].second, ns->GrevilleAbcissa(0, ij[k].first), ns->GrevilleAbcissa(1, ij[k].second),
                                 at[k] + roots[k].t * nor[k]});
        }
    if (none || many) {
        r.why = many ? std::to_string(many) + " control point(s) have more than one root along the normal within MaxDepth (the shape changes topology there)"
                     : std::to_string(none) + " control point(s) have no root along the normal within MaxDepth";
        return nullptr;
    }
    auto shift = [&](int i, int j, const ON_3dVector& d) {
        ON_4dPoint cv;
        ns->GetCV(i, j, cv);
        const double wt = ns->IsRational() ? cv.w : 1.0;
        cv.x += d.x * wt, cv.y += d.y * wt, cv.z += d.z * wt;
        if (!ns->IsRational()) cv.w = 1;
        ns->SetCV(i, j, cv);
    };
    // Moved by the root, then corrected a few rounds so the surface passes through each target at its Greville point.
    for (const Move& m : moves) shift(m.i, m.j, m.target - ns->PointAt(m.u, m.v));
    for (int round = 0; round < 16; ++round) {
        std::vector<ON_3dVector> d(moves.size());
        double worst = 0;
        for (size_t k = 0; k < moves.size(); ++k) {
            d[k] = moves[k].target - ns->PointAt(moves[k].u, moves[k].v);
            worst = std::max(worst, d[k].Length());
        }
        r.deviation = worst;
        if (worst < 1e-9 * (1 + rg.depth)) break;
        for (size_t k = 0; k < moves.size(); ++k) shift(moves[k].i, moves[k].j, d[k]);
    }
    r.moved = int(moves.size());
    r.outsideChecked = ns->CVCount(0) * ns->CVCount(1) - r.moved;
    return ns;
}

bool closedMeshOk(const ON_Mesh& m)
{
    const Welded w = weld(m);
    std::map<std::pair<int, int>, int> c;
    for (const Tri& t : w.T)
        for (int e = 0; e < 3; ++e) {
            const int a = t[size_t(e)], b = t[size_t((e + 1) % 3)];
            ++c[{std::min(a, b), std::max(a, b)}];
        }
    if (c.empty()) return false;
    for (const auto& [k, n] : c)
        if (n != 2) return false;
    return true;
}

ON_Mesh meshOf(const ON_Geometry& g, double tol)
{
    ON_Mesh m;
    if (const auto* me = ON_Mesh::Cast(&g)) m = *me;
    else if (const auto* b = ON_Brep::Cast(&g)) {
        MeshSettings ms;
        ms.maxDeviation = tol;
        ms.maxAngle = 8;
        m = closedMesh(*b, ms);
    } else if (const auto* e = ON_Extrusion::Cast(&g)) {
        std::unique_ptr<ON_Brep> b(e->BrepForm());
        if (b) return meshOf(*b, tol);
    } else
        m = meshForRemesh(g);
    m.ConvertQuadsToTriangles();
    return m;
}

// ---- Replace through card 54A's engine
// Card SDFR-2: the base goes in as a sampled part with its own object as `source` (a polysurface as it is, not our mesh
// of it), the way SDFFromObjects' parts do, so SDFToMesh Keep=Exact and this layer mesh the kept faces the same way (and
// pick up the same fixes, card 54-FIX's even flat faces).
bool replaceWith(const ON_Geometry& base, const ON_Mesh& baseMesh, const SdfObject& part, const FieldDef* mask, const SdfRegionSettings& s,
                 SdfRegionResult& r)
{
    if (!closedMeshOk(baseMesh)) return r.why = "Replace needs a closed object (this one has open or non-manifold edges)", false;
    std::string why;
    auto grid = sdfFieldFromMeshes({&baseMesh}, 32, &why);
    if (!grid) return r.why = why.empty() ? "the object could not be sampled" : why, false;
    SdfTree t;
    t.resolution = std::clamp(s.resolution, 8, 512);
    SdfNode b;
    b.shape = SdfShape::Field;
    b.name = "Base";
    b.field = std::move(grid);
    if (ON_Brep::Cast(&base) || ON_Mesh::Cast(&base)) b.source = std::shared_ptr<const ON_Geometry>(base.Duplicate());
    else b.source = std::make_shared<ON_Mesh>(baseMesh);
    t.root.children.push_back(std::move(b));
    SdfNode p = part.tree.root;
    p.xform = part.toWorld * p.xform;
    p.op = s.op;
    p.blend = std::max(0.0, s.blend);
    p.name = "Part";
    t.root.children.push_back(std::move(p));
    SdfExactSettings es;
    es.resolution = t.resolution;
    es.tolerance = s.tolerance;
    if (mask) es.region = [mask](const ON_3dPoint& q) { return fieldValue(*mask, q); };
    SdfExactResult er = sdfExactMesh(t, es);
    if (!er.ok()) return r.why = er.why.empty() ? "no surface came out" : er.why, false;
    r.deviation = er.patchDeviation;
    r.regionPoints = 0;
    for (int fs : er.faceSource) r.regionPoints += fs != 0;
    // Card SDFR-2: the engine's stitching can leave a tiny ring open where a sharp seam crosses one of the object's own
    // creases (three surfaces meet there: the box's two faces and the part; the cut points of the sides do not land on
    // one another's edges). The object is closed, so every ring left is such a gap: rings much shorter than the patch
    // grid's cell are filled flat (MeshHoles), the rest reported.
    if (er.nakedEdges) {
        const double cell = er.h > 0 ? er.h : 1e-3;
        int filled = 0, left = 0;
        for (int round = 0; round < 3; ++round) {
            const auto holes = meshHoles(er.mesh);
            if (holes.empty()) break;
            int now = 0;
            left = 0;
            for (const MeshHole& h : holes) {
                if (h.length <= 8 * cell && fillMeshHole(er.mesh, h) > 0) ++now;
                else ++left;
            }
            filled += now;
            if (!now) break;  // the rest cannot be filled (indices changed after a fill: looked at again)
        }
        if (filled) r.reason += (r.reason.empty() ? "" : "; ") + std::to_string(filled) + " small gap(s) at the object's creases closed";
        if (!closedMeshOk(er.mesh)) r.reason += (r.reason.empty() ? "" : "; ") + std::to_string(std::max(left, 1)) + " open ring(s) left";
    }
    r.geometry = std::make_unique<ON_Mesh>(std::move(er.mesh));
    return true;
}

}  // namespace

std::string SdfRegionResult::text() const
{
    char buf[256];
    std::string t = mode + (reason.empty() ? "" : " (" + reason + ")") + ": ";
    if (mode == "Displace") std::snprintf(buf, sizeof buf, "%d of %d point(s) moved, ", moved, regionPoints), t += buf;
    std::snprintf(buf, sizeof buf, "deviation %.3g, ", deviation);
    t += buf;
    t += outsideUnchanged ? "outside unchanged" : "some points outside changed";
    std::snprintf(buf, sizeof buf, " (%d checked), %.2f s", outsideChecked, seconds);
    return t + buf;
}

SdfRegionResult sdfRegionApply(const ON_Geometry& base, const SdfObject& part, const FieldDef* mask, const SdfRegionSettings& s)
{
    const auto t0 = Clock::now();
    SdfRegionResult r;
    const ON_BoundingBox box = base.BoundingBox();
    if (!box.IsValid()) {
        r.why = "the object has no size";
        return r;
    }
    const double longest = std::max({box.m_max.x - box.m_min.x, box.m_max.y - box.m_min.y, box.m_max.z - box.m_min.z, 1e-9});
    const SdfTree pt = partInModel(part);
    SdfField pf(pt);
    Region rg;
    rg.part = &pf;
    rg.mask = mask;
    rg.op = s.op;
    rg.k = std::max(0.0, s.blend);
    rg.depth = s.maxDepth > 0 ? s.maxDepth : 0.25 * longest;
    const double h = longest / std::clamp(s.resolution, 8, 1024);
    std::string mode = s.mode;
    std::transform(mode.begin(), mode.end(), mode.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    if (mode != "displace" && mode != "replace") mode = "auto";

    // The object's own points (to check what is left as it was) and its mesh.
    const ON_Surface* srf = ON_Surface::Cast(&base);
    const ON_Brep* brep = ON_Brep::Cast(&base);
    bool reversed = false;
    if (brep && brep->m_F.Count() == 1 && brep->FaceIsSurface(0)) {
        srf = brep->m_F[0].SurfaceOf();
        reversed = brep->m_F[0].m_bRev;
    } else if (brep) srf = nullptr;
    if (ON_Extrusion::Cast(&base)) srf = nullptr;

    std::string displaceWhy;
    bool done = false;
    if (mode != "replace") {
        SdfRegionResult d;
        if (srf) {
            if (auto ns = displaceSurface(*srf, reversed, rg, h, d)) {
                if (brep) {
                    // An untrimmed face: a new one from the moved surface (the same way round).
                    auto nb = std::make_unique<ON_Brep>();
                    ON_NurbsSurface* raw = ns.release();
                    if (nb->Create(raw) && nb->m_F.Count() == 1) {
                        if (reversed) nb->FlipFace(nb->m_F[0]);
                        d.geometry = std::move(nb);
                    } else {
                        delete raw;
                        d.why = "the displaced surface could not be made a polysurface";
                    }
                } else {
                    d.geometry = std::move(ns);
                }
            }
        } else {
            displaceMesh(meshOf(base, s.tolerance), rg, h, d);
        }
        if (d.geometry) {
            r = std::move(d);
            r.mode = "Displace";
            r.reason = mode == "auto" ? "one root along every normal within MaxDepth" : "asked";
            if (!srf && !ON_Mesh::Cast(&base)) r.reason += "; the object was meshed first";
            done = true;
        } else {
            displaceWhy = d.why.empty() ? "it could not be displaced" : d.why;
            if (mode == "displace") {
                r.why = "Displace: " + displaceWhy;
                return r;
            }
        }
    }
    if (!done) {
        SdfRegionResult q;
        q.mode = "Replace";
        q.reason = mode == "auto" ? "Auto: " + displaceWhy : "asked";
        if (!replaceWith(base, meshOf(base, s.tolerance), part, mask, s, q)) {
            r.why = (mode == "auto" ? "Displace: " + displaceWhy + "; Replace: " : "Replace: ") + q.why;
            return r;
        }
        r = std::move(q);
    }

    // What the part cannot reach is left exactly as it was. (A surface: the control points not moved are untouched by
    // construction; knots put in change the ones near the region without changing the shape.)
    if (srf && r.mode == "Displace") {
        r.seconds = since(t0);
        return r;
    }
    std::vector<ON_3dPoint> mine, theirs;
    if (const ON_Mesh* bm = ON_Mesh::Cast(&base)) {
        for (int v = 0; v < bm->VertexCount(); ++v) mine.push_back(bm->Vertex(v));
    } else if (srf && r.mode == "Displace") {
        // The control points with Greville points outside the region: compared below by place (knots added keep them).
        ON_NurbsSurface ns;
        if (srf->GetNurbForm(ns))
            for (int i = 0; i < ns.CVCount(0); ++i)
                for (int j = 0; j < ns.CVCount(1); ++j) {
                    ON_3dPoint p;
                    ns.GetCV(i, j, p);
                    mine.push_back(p);
                }
    } else {
        const ON_Mesh bm = meshOf(base, s.tolerance);
        for (int v = 0; v < bm.VertexCount(); ++v) mine.push_back(bm.Vertex(v));
    }
    if (const ON_Mesh* m = ON_Mesh::Cast(r.geometry.get())) {
        for (int v = 0; v < m->VertexCount(); ++v) theirs.push_back(m->Vertex(v));
    } else {
        const ON_NurbsSurface* ns = ON_NurbsSurface::Cast(r.geometry.get());
        if (const ON_Brep* b = ON_Brep::Cast(r.geometry.get())) ns = ON_NurbsSurface::Cast(b->m_S[b->m_F[0].m_si]);
        if (ns)
            for (int i = 0; i < ns->CVCount(0); ++i)
                for (int j = 0; j < ns->CVCount(1); ++j) {
                    ON_3dPoint p;
                    ns->GetCV(i, j, p);
                    theirs.push_back(p);
                }
    }
    std::map<std::array<double, 3>, int> have;
    for (const ON_3dPoint& p : theirs) have[{p.x, p.y, p.z}] = 1;
    // A control point outside the region but within the knots put in is changed by the knots (not moved): only those
    // whose place the part cannot reach by twice the depth are counted.
    for (const ON_3dPoint& p : mine) {
        if (rg.weight(p) > 0 && (rg.op == SdfOp::Intersect || std::abs(pf.distance(p)) <= 2 * rg.depth + rg.k + 4 * h)) continue;
        ++r.outsideChecked;
        if (!have.count({p.x, p.y, p.z})) r.outsideUnchanged = false;
    }
    r.seconds = since(t0);
    return r;
}

void sdfRegionAfterReplace(Document& doc, std::uint64_t id)
{
    const Object* o = doc.find(id);
    if (!o || !o->geometry || ON_UuidIsNil(o->uuid) || !isSdf(*o->geometry)) return;
    char buf[64];
    ON_UuidToString(o->uuid, buf);
    std::string u = buf;
    std::transform(u.begin(), u.end(), u.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    const std::shared_ptr<const ON_Geometry> shape = o->geometry;
    std::vector<std::pair<ObjectId, std::vector<size_t>>> users;
    for (const Object& t : doc.objects()) {
        if (!t.modifiers || t.id == id) continue;
        std::vector<size_t> idx;
        for (size_t i = 0; i < t.modifiers->layers.size(); ++i) {
            const Modifier& m = t.modifiers->layers[i];
            if (m.kind != ModKind::SdfRegion || !m.param("Part")) continue;
            std::string p = m.param("Part")->text;
            std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            if (p == u) idx.push_back(i);
        }
        if (!idx.empty()) users.emplace_back(t.id, idx);
    }
    for (const auto& [target, idx] : users) {
        const Object* t = doc.find(target);
        if (!t || !t->modifiers) continue;
        auto n = editedCopy(*t->modifiers, idx.front());
        for (size_t i : idx) n->layers[i].param("Shape")->geometry = shape;
        applyStack(doc, target, n);
    }
}

}  // namespace dn
