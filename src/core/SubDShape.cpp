// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34C (docs/commands/ai_freeform.md): SubD shaping measured on the limit surface. See SubDShape.h.
#include "core/SubDShape.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "core/CageTopology.h"
#include "core/SubD.h"
#include "core/SubDRegions.h"
#include "core/SubDRelax.h"

namespace dn {

namespace {

void fail(std::string* why, const std::string& w)
{
    if (why) *why = w;
}

std::vector<const ON_SubDVertex*> verticesById(const ON_SubD& s)
{
    std::vector<const ON_SubDVertex*> out;
    ON_SubDVertexIterator vit(s);
    for (const ON_SubDVertex* v = vit.FirstVertex(); v; v = vit.NextVertex()) out.push_back(v);
    std::sort(out.begin(), out.end(), [](auto* a, auto* b) { return a->m_id < b->m_id; });
    return out;
}

ON_3dVector limitNormal(const ON_SubDVertex* v)
{
    ON_3dVector sum(0, 0, 0);
    for (unsigned k = 0; k < v->FaceCount(); ++k) {
        ON_3dVector n = v->SurfaceNormal(v->Face(k), true);
        if (n.IsValid() && n.Unitize()) sum += n;
    }
    if (!sum.Unitize()) sum = ON_3dVector::ZeroVector;
    return sum;
}

double sizeOf(const std::vector<ON_3dPoint>& pts)
{
    ON_BoundingBox b;
    for (const auto& p : pts) b.Set(p, b.IsValid());
    return b.IsValid() ? std::max(b.Diagonal().Length(), 1e-9) : 1;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", std::fabs(v) < 1e-9 ? 0.0 : v);
    return b;
}

// ---- distance from a point to a mesh (brute force: the meshes measured here are small)

ON_3dPoint closestOnTriangle(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& c)
{
    const ON_3dVector ab = b - a, ac = c - a, ap = p - a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return a;
    const ON_3dVector bp = p - b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    const double denom = 1 / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

struct Tris {
    std::vector<ON_3dPoint> a, b, c;
    std::vector<ON_3dPoint> mid;
    std::vector<double> reach;
    // Card CMDFIX2 (11): the triangles in a grid of cubes, so a point's nearest triangle is looked for near it, ring by
    // ring outwards, not among all of them (OffsetSubD asked 2000 points 14 times against 12,800 triangles: 2.3 of
    // its 4 s on a 100-face panel).
    ON_3dPoint lo;
    double cell = 1;
    int nx = 1, ny = 1, nz = 1;
    std::vector<std::vector<int>> cells;
    explicit Tris(const ON_Mesh& m)
    {
        for (int i = 0; i < m.FaceCount(); ++i) {
            const ON_MeshFace& f = m.m_F[i];
            auto add = [&](int x, int y, int z) {
                a.push_back(m.Vertex(x)), b.push_back(m.Vertex(y)), c.push_back(m.Vertex(z));
                const ON_3dPoint mm = (a.back() + b.back() + c.back()) / 3;
                mid.push_back(mm);
                reach.push_back(std::max({mm.DistanceTo(a.back()), mm.DistanceTo(b.back()), mm.DistanceTo(c.back())}));
            };
            add(f.vi[0], f.vi[1], f.vi[2]);
            if (f.IsQuad()) add(f.vi[0], f.vi[2], f.vi[3]);
        }
        if (a.empty()) return;
        ON_BoundingBox box;
        for (size_t i = 0; i < a.size(); ++i) box.Set(a[i], box.IsValid()), box.Set(b[i], true), box.Set(c[i], true);
        const ON_3dVector d = box.Diagonal();
        const double big = std::max({d.x, d.y, d.z, 1e-9});
        // About as many cells as triangles over the box's extent (a surface fills a thin layer of the cubes).
        cell = std::max(big / 256.0, std::cbrt(std::max(d.x, big * 1e-3) * std::max(d.y, big * 1e-3) * std::max(d.z, big * 1e-3) / double(a.size())));
        lo = box.m_min;
        for (;;) {  // at most about 8 cells a triangle
            nx = std::max(1, int(d.x / cell) + 1), ny = std::max(1, int(d.y / cell) + 1), nz = std::max(1, int(d.z / cell) + 1);
            if (double(nx) * ny * nz <= 8.0 * double(a.size()) + 64) break;
            cell *= 1.25;
        }
        cells.assign(size_t(nx) * size_t(ny) * size_t(nz), {});
        for (size_t i = 0; i < a.size(); ++i) {
            ON_BoundingBox t;
            t.Set(a[i], false), t.Set(b[i], true), t.Set(c[i], true);
            int i0[3], i1[3];
            index(t.m_min, i0), index(t.m_max, i1);
            for (int z = i0[2]; z <= i1[2]; ++z)
                for (int y = i0[1]; y <= i1[1]; ++y)
                    for (int x = i0[0]; x <= i1[0]; ++x) cells[at(x, y, z)].push_back(int(i));
        }
    }
    void index(const ON_3dPoint& p, int out[3]) const
    {
        const int n[3] = {nx, ny, nz};
        for (int k = 0; k < 3; ++k) out[k] = std::clamp(int(std::floor((p[k] - lo[k]) / cell)), 0, n[k] - 1);
    }
    size_t at(int x, int y, int z) const { return (size_t(z) * size_t(ny) + size_t(y)) * size_t(nx) + size_t(x); }
    // Calls `visit(triangle)` ring by ring of cells round p until `best()` is nearer than the next ring can be.
    template <class Visit, class Best>
    void around(const ON_3dPoint& p, Visit visit, Best best) const
    {
        int c0[3];
        index(p, c0);
        const int most = std::max({nx, ny, nz});
        for (int r = 0; r <= most; ++r) {
            if (r >= 1 && double(r - 1) * cell >= best()) return;  // every cell of ring r is at least (r-1) cells off
            for (int z = c0[2] - r; z <= c0[2] + r; ++z) {
                if (z < 0 || z >= nz) continue;
                for (int y = c0[1] - r; y <= c0[1] + r; ++y) {
                    if (y < 0 || y >= ny) continue;
                    const bool edge = z == c0[2] - r || z == c0[2] + r || y == c0[1] - r || y == c0[1] + r;
                    for (int x = c0[0] - r; x <= c0[0] + r; x += (edge ? 1 : std::max(1, 2 * r))) {
                        if (x < 0 || x >= nx) continue;
                        for (int i : cells[at(x, y, z)]) visit(size_t(i));
                    }
                }
            }
        }
    }
    // The nearest point and its triangle's normal (by the triangle's winding).
    double nearest(const ON_3dPoint& p, ON_3dPoint& at, ON_3dVector& normal) const
    {
        double best = ON_DBL_MAX;
        around(
            p,
            [&](size_t i) {
                if (p.DistanceTo(mid[i]) - reach[i] >= best) return;
                const ON_3dPoint q = closestOnTriangle(p, a[i], b[i], c[i]);
                if (const double d = p.DistanceTo(q); d < best) {
                    best = d, at = q;
                    normal = ON_CrossProduct(b[i] - a[i], c[i] - a[i]);
                    normal.Unitize();
                }
            },
            [&] { return best; });
        return best;
    }
    double distance(const ON_3dPoint& p) const
    {
        double best = ON_DBL_MAX;
        around(
            p,
            [&](size_t i) {
                if (p.DistanceTo(mid[i]) - reach[i] >= best) return;
                best = std::min(best, p.DistanceTo(closestOnTriangle(p, a[i], b[i], c[i])));
            },
            [&] { return best; });
        return best;
    }
};

void measureInto(OffsetMeasure& m, const std::vector<double>& d)
{
    m.samples = int(d.size());
    if (d.empty()) return;
    m.min = *std::min_element(d.begin(), d.end());
    m.max = *std::max_element(d.begin(), d.end());
    double s = 0;
    for (double x : d) s += x;
    m.mean = s / double(d.size());
}

int levelsFor(const ON_SubD& s) { return s.FaceCount() > 2000 ? 1 : 2; }
// Card 39C2: the old surface a layer is measured against, finer on a coarse cage (at level 2 a 2 x 2 x 2 box's mesh lies
// up to 1.5 % of an offset of 300 inside its rounded corners, and the fit chased its chords).
int oldLevelsFor(const ON_SubD& s) { return s.FaceCount() <= 40 ? 4 : s.FaceCount() <= 400 ? 3 : levelsFor(s); }

}  // namespace

std::string OffsetMeasure::text() const
{
    if (!samples) return "not measured";
    return num(min) + " to " + num(max) + ", mean " + num(mean) + " (" + std::to_string(samples) + " points of the smooth surface" +
           (refined ? std::string("; the SubD subdivided once first, for an even layer") : std::string()) + ")";
}

LimitPoints limitPoints(const ON_SubD& s)
{
    LimitPoints out;
    for (const ON_SubDVertex* v : verticesById(s)) {
        out.p.push_back(v->SurfacePoint());
        out.n.push_back(limitNormal(v));
    }
    return out;
}

double fitLimitPoints(SubDNet& net, const std::vector<ON_3dPoint>& target, const std::vector<char>& free, int rounds, double tol)
{
    auto s = subdOfNet(net);
    if (!s) return ON_DBL_MAX;
    const auto vs = verticesById(*s);
    if (vs.size() != net.pts.size() || target.size() != net.pts.size() || free.size() != net.pts.size()) return ON_DBL_MAX;
    double worst = 0;
    for (int r = 0; r < rounds; ++r) {
        worst = 0;
        std::vector<ON_3dPoint> next(vs.size());
        for (size_t i = 0; i < vs.size(); ++i) {
            next[i] = vs[i]->ControlNetPoint();
            if (!free[i]) continue;
            const ON_3dPoint L = vs[i]->SurfacePoint();
            worst = std::max(worst, L.DistanceTo(target[i]));
            next[i] = next[i] + (target[i] - L);
        }
        if (worst <= tol) break;
        for (size_t i = 0; i < vs.size(); ++i)
            if (free[i]) const_cast<ON_SubDVertex*>(vs[i])->SetControlNetPoint(next[i], true);
        s->ClearEvaluationCache();
    }
    // The miss after the last move.
    worst = 0;
    for (size_t i = 0; i < vs.size(); ++i) {
        net.pts[i] = vs[i]->ControlNetPoint();
        if (free[i]) worst = std::max(worst, vs[i]->SurfacePoint().DistanceTo(target[i]));
    }
    return worst;
}

namespace {

// Card 37E: the way each point moves for an offset of 1. Smooth points: the limit normal. A point on a crease or a
// corner: the mitre of the faces' planes round it (the faces grouped by their normals, the groups' planes each moved 1),
// so the wall keeps its thickness at a creased rim (a creased box thickened 300 inward measured 173 at its 90 degree
// rims with the limit normal there, the diagonal). At most 3 long (a very sharp crease).
std::vector<ON_3dVector> offsetDirections(const SubDNet& net, const std::vector<ON_3dVector>& limitN)
{
    std::vector<ON_3dVector> out = limitN;
    std::vector<char> sharp(net.pts.size(), 0);
    for (const auto& [a, b] : net.creases) {
        if (a >= 0 && size_t(a) < sharp.size()) sharp[size_t(a)] = 1;
        if (b >= 0 && size_t(b) < sharp.size()) sharp[size_t(b)] = 1;
    }
    for (int c : net.corners)
        if (c >= 0 && size_t(c) < sharp.size()) sharp[size_t(c)] = 1;
    std::vector<std::vector<int>> facesAt(net.pts.size());
    for (size_t f = 0; f < net.faces.size(); ++f)
        for (int v : net.faces[f])
            if (v >= 0 && size_t(v) < facesAt.size()) facesAt[size_t(v)].push_back(int(f));
    const double groupCos = std::cos(20.0 * ON_PI / 180);
    for (size_t i = 0; i < net.pts.size(); ++i) {
        if (!sharp[i] || facesAt[i].empty() || i >= limitN.size()) continue;
        std::vector<ON_3dVector> groups;  // summed normals
        for (int f : facesAt[i]) {
            const ON_3dVector n = net.normal(f);
            bool joined = false;
            for (ON_3dVector& g : groups) {
                ON_3dVector u = g;
                if (u.Unitize() && u * n >= groupCos) {
                    g += n;
                    joined = true;
                    break;
                }
            }
            if (!joined) groups.push_back(n);
        }
        if (groups.size() < 2) continue;
        // m . n_k = 1 for each group's unit normal n_k, least squares, nudged towards the limit normal (two groups leave
        // the direction along the crease free).
        double A[3][3] = {{0, 0, 0}, {0, 0, 0}, {0, 0, 0}}, b[3] = {0, 0, 0};
        const double eps = 1e-3;
        for (ON_3dVector g : groups) {
            if (!g.Unitize()) continue;
            for (int r = 0; r < 3; ++r) {
                b[r] += g[r];
                for (int c = 0; c < 3; ++c) A[r][c] += g[r] * g[c];
            }
        }
        for (int r = 0; r < 3; ++r) A[r][r] += eps, b[r] += eps * limitN[i][r];
        ON_Matrix M(3, 3);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) M[r][c] = A[r][c];
        if (!M.Invert(1e-12)) continue;
        ON_3dVector m(0, 0, 0);
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c) m[r] += M[r][c] * b[c];
        if (!(m * limitN[i] > 0) || m.Length() > 3) continue;
        out[i] = m;
    }
    return out;
}

}  // namespace

namespace {
bool fitRegionOffset(SubDNet& net, const ON_SubD& old, const std::set<unsigned>& ids, const std::vector<char>& free, double thickness,
                     const ON_3dVector& outward, double* spreadOut, size_t most = 160);
}  // namespace

std::unique_ptr<ON_SubD> subdOffsetTrue(const ON_SubD& s0, double distance, bool solid, OffsetMeasure* measured, std::string* why,
                                        bool mayRefine)
{
    // One offset of `s`: the control points moved until the offset's limit points lie the distance out, then (card 39C2)
    // the whole drawn surface fitted to lie the distance off the old one (least squares, then the worst places pulled
    // in), as a group's thicken does, for nets of up to 400 points. Fitted at the limit points only, a coarse cage's
    // offset strayed between them (a 2 x 2 x 2 box offset 300: 289 to 304, and 260 to 300 inwards; a 3 x 3 x 2 box offset
    // 400: 337 to 456). Measured: points of the offset smooth surface, their distance to the old one.
    std::string* said = why;
    auto once = [&](const ON_SubD& s, SubDNet& net, SubDNet& moved, OffsetMeasure& m) -> bool {
        net = subdNet(s);
        if (net.pts.empty()) return fail(said, "The SubD has no control points."), false;
        const LimitPoints L = limitPoints(s);
        if (L.p.size() != net.pts.size()) return fail(said, "The SubD's points could not be read."), false;
        moved = net;
        std::vector<ON_3dPoint> target(net.pts.size());
        const std::vector<ON_3dVector> dir = offsetDirections(net, L.n);
        for (size_t i = 0; i < net.pts.size(); ++i) {
            target[i] = L.p[i] + distance * dir[i];
            moved.pts[i] = net.pts[i] + distance * dir[i];
        }
        const double size = sizeOf(net.pts);
        const double miss = fitLimitPoints(moved, target, std::vector<char>(net.pts.size(), 1), 80, 1e-7 * size);
        if (!(miss < ON_DBL_MAX)) return fail(said, "The offset could not be fitted."), false;
        std::set<unsigned> ids;
        for (size_t f = 0; f < net.faces.size(); ++f) ids.insert(unsigned(f + 1));
        fitRegionOffset(moved, s, ids, std::vector<char>(net.pts.size(), 1), distance, ON_3dVector::ZeroVector, nullptr, 400);
        m = OffsetMeasure();
        m.fitMiss = miss;
        auto off = subdOfNet(moved, &s);
        if (off) {
            const Tris old(subdSurfaceMesh(s, oldLevelsFor(s)));
            const ON_Mesh mesh = subdSurfaceMesh(*off, levelsFor(*off));
            std::vector<double> d;
            const int n = mesh.VertexCount();
            const int step = std::max(1, n / 1500);
            for (int i = 0; i < n; i += step) d.push_back(old.distance(mesh.Vertex(i)));
            measureInto(m, d);
        }
        return true;
    };
    SubDNet net, moved;
    OffsetMeasure m;
    if (!once(s0, net, moved, m)) return nullptr;
    // Card 39C2: still uneven (over 1 % of the distance either way) on a small cage: the SubD subdivided once (the same
    // smooth surface, four times the faces) and offset again, the evener kept.
    std::unique_ptr<ON_SubD> fine;
    const auto uneven = [&](const OffsetMeasure& x) {
        return x.samples ? std::max(std::abs(x.min - std::abs(distance)), std::abs(x.max - std::abs(distance))) / std::abs(distance) : ON_DBL_MAX;
    };
    if (mayRefine && uneven(m) > 0.01 && s0.FaceCount() * 4 <= 2000) {
        auto f = std::make_unique<ON_SubD>(s0);
        if (f->GlobalSubdivide(1)) {
            f->ClearLowerSubdivisionLevels(1);
            SubDNet n2, m2;
            OffsetMeasure x;
            std::string w;
            said = &w;
            const bool ok = once(*f, n2, m2, x);
            said = why;
            if (ok && uneven(x) < uneven(m)) {
                x.refined = 1;
                net = std::move(n2), moved = std::move(m2), m = x, fine = std::move(f);
            }
        }
    }
    if (measured) *measured = m;
    const ON_SubD& base = fine ? *fine : s0;
    std::vector<ON_3dVector> by(net.pts.size());
    for (size_t i = 0; i < net.pts.size(); ++i) by[i] = moved.pts[i] - net.pts[i];
    if (!offsetNet(net, 1.0, by, solid, why)) return nullptr;
    return subdOfNet(net, &base, why);
}

std::unique_ptr<ON_SubD> subdOffsetNetOnly(const ON_SubD& s, double distance, bool solid, OffsetMeasure* measured, std::string* why)
{
    SubDNet net = subdNet(s);
    if (net.pts.empty()) return fail(why, "The SubD has no control points."), nullptr;
    const LimitPoints L = limitPoints(s);
    if (L.p.size() != net.pts.size()) return fail(why, "The SubD's points could not be read."), nullptr;
    const std::vector<ON_3dVector> dir = offsetDirections(net, L.n);
    std::vector<ON_3dVector> by(net.pts.size());
    for (size_t i = 0; i < net.pts.size(); ++i) by[i] = distance * dir[i];
    SubDNet moved = net;
    for (size_t i = 0; i < net.pts.size(); ++i) moved.pts[i] = net.pts[i] + by[i];
    if (measured) {
        *measured = OffsetMeasure();
        if (auto off = subdOfNet(moved, &s)) {
            const Tris old(subdSurfaceMesh(s, oldLevelsFor(s)));
            const ON_Mesh mesh = subdSurfaceMesh(*off, levelsFor(*off));
            std::vector<double> d;
            const int n = mesh.VertexCount();
            const int step = std::max(1, n / 1500);
            for (int i = 0; i < n; i += step) d.push_back(old.distance(mesh.Vertex(i)));
            measureInto(*measured, d);
        }
    }
    if (!offsetNet(net, 1.0, by, solid, why)) return nullptr;
    return subdOfNet(net, &s, why);
}

namespace {

// The points the region's faces are drawn with (vertices of the drawn mesh's faces owned by them), in one order for
// every net of the same topology. False when the SubD cannot be made.
bool regionPoints(const SubDNet& net, const ON_SubD& like, const std::set<unsigned>& ids, std::vector<int>* which, std::vector<ON_3dPoint>& out)
{
    auto made = subdOfNet(net, &like);
    if (!made) return false;
    std::shared_ptr<const ON_Geometry> g(made.release());
    const auto shown = cachedSubDShown(g);
    if (!shown) return false;
    std::vector<int> local;
    std::vector<int>& vs = which ? *which : local;
    if (vs.empty()) {
        std::set<int> verts;
        for (int i = 0; i < shown->mesh.FaceCount() && i < int(shown->faceOwner.size()); ++i)
            if (ids.count(shown->faceOwner[size_t(i)])) {
                const ON_MeshFace& mf = shown->mesh.m_F[i];
                for (int k = 0; k < (mf.IsQuad() ? 4 : 3); ++k) verts.insert(mf.vi[k]);
            }
        vs.assign(verts.begin(), verts.end());
    }
    out.clear();
    for (int v : vs) {
        if (v >= shown->mesh.VertexCount()) return false;
        out.push_back(shown->mesh.Vertex(v));
    }
    return true;
}

// Card CMDFIX2 (11): for each of the drawn points `which` (regionPoints' order), the net faces whose drawn faces use it.
bool drawnPointFaces(const SubDNet& net, const ON_SubD& like, const std::vector<int>& which, std::vector<std::vector<int>>& out)
{
    auto made = subdOfNet(net, &like);
    if (!made) return false;
    const SubDIndex x = subdIndex(*made);
    std::shared_ptr<const ON_Geometry> g(made.release());
    const auto shown = cachedSubDShown(g);
    if (!shown) return false;
    std::map<int, std::vector<int>> facesOf;  // drawn vertex -> net faces
    for (int i = 0; i < shown->mesh.FaceCount() && i < int(shown->faceOwner.size()); ++i) {
        const int f = x.face(shown->faceOwner[size_t(i)]);
        if (f < 0) continue;
        const ON_MeshFace& mf = shown->mesh.m_F[i];
        for (int k = 0; k < (mf.IsQuad() ? 4 : 3); ++k) {
            auto& v = facesOf[mf.vi[k]];
            if (std::find(v.begin(), v.end(), f) == v.end()) v.push_back(f);
        }
    }
    out.assign(which.size(), {});
    for (size_t i = 0; i < which.size(); ++i)
        if (auto it = facesOf.find(which[i]); it != facesOf.end()) out[i] = it->second;
    return true;
}

// Batch 35 (34F issue 4): the region's free points moved so its drawn surface lies `thickness` off the old surface
// everywhere over it, not only at the control points' limit points: least squares over the drawn points (the limit
// surface is linear in the control points, so each point's pull is measured once), each aimed at its nearest point
// on the old surface moved the thickness along the normal there, a few rounds. A coarse cage's whole roof thickened 400
// measured 38 to 582 with the fit at the limit points only. Gives false (the net as it was) when it does not help.
// Card 39C2: `outward` zero (a whole closed SubD, OffsetSubD) takes each point's own side: the old surface's normal
// turned towards the point when the thickness is positive (away when negative). `most` free points at most.
bool fitRegionOffset(SubDNet& net, const ON_SubD& old, const std::set<unsigned>& ids, const std::vector<char>& free, double thickness,
                     const ON_3dVector& outward, double* spreadOut, size_t most)
{
    std::vector<int> freeIdx;
    for (size_t i = 0; i < free.size(); ++i)
        if (free[i]) freeIdx.push_back(int(i));
    const size_t n = freeIdx.size();
    if (n == 0 || n > most) return false;
    const bool perPoint = outward.IsZero();
    std::vector<int> which;
    std::vector<ON_3dPoint> p0;
    if (!regionPoints(net, old, ids, &which, p0) || p0.size() < n) return false;
    // Card 39C2: at most about 2000 of them (every k-th; a whole SubD's drawn mesh has many more), still several per
    // free point.
    if (which.size() > 2000 && which.size() / 2000 >= 1) {
        const size_t k = (which.size() + 1999) / 2000;
        std::vector<int> fewer;
        for (size_t i = 0; i < which.size(); i += k) fewer.push_back(which[i]);
        if (fewer.size() >= 4 * n) {
            which = std::move(fewer);
            if (!regionPoints(net, old, ids, &which, p0)) return false;
        }
    }
    const size_t m = p0.size();
    // Each free point's pull on the drawn points (moved 1 along x: they move w along x), row by row: only the points
    // that pull on a drawn point are kept (A is sparse).
    const double h = std::max(1e-3 * sizeOf(net.pts), 1e-6);
    std::vector<std::vector<std::pair<int, double>>> A(m);
    // Card CMDFIX2 (11): a control point pulls only on the smooth surface over the faces round it (a face's surface
    // comes from its own points and those of the faces touching it). Points whose reach no drawn point shares are moved
    // together, one SubD made for each such group instead of one for each point (a 100-face panel: about 20 instead of
    // 121; it took about 3.5 s). The pulls are the same as point by point (the surface is linear in its points).
    std::vector<std::vector<int>> pulls(m);  // the free points (index into freeIdx) that may pull on each drawn point
    bool grouped = std::getenv("DNURBS_OFFSET_POINT_BY_POINT") == nullptr;  // the old way, to compare
    if (grouped) {
        std::vector<std::vector<int>> owners;
        if (!drawnPointFaces(net, old, which, owners) || owners.size() != m) grouped = false;
        if (grouped) {
            std::vector<int> slot(net.pts.size(), -1);
            for (size_t j = 0; j < n; ++j) slot[size_t(freeIdx[j])] = int(j);
            std::vector<std::vector<int>> facesAt(net.pts.size());
            for (size_t f = 0; f < net.faces.size(); ++f)
                for (int v : net.faces[f])
                    if (v >= 0 && size_t(v) < facesAt.size()) facesAt[size_t(v)].push_back(int(f));
            std::map<int, std::vector<int>> reach;  // a net face -> the free points of it and of the faces touching it
            auto reachOf = [&](int f) -> const std::vector<int>& {
                auto it = reach.find(f);
                if (it != reach.end()) return it->second;
                std::set<int> pts;
                for (int v : net.faces[size_t(f)])
                    for (int g : facesAt[size_t(v)])
                        for (int u : net.faces[size_t(g)])
                            if (slot[size_t(u)] >= 0) pts.insert(slot[size_t(u)]);
                return reach[f] = std::vector<int>(pts.begin(), pts.end());
            };
            for (size_t i = 0; i < m; ++i) {
                std::set<int> c;
                for (int f : owners[i]) c.insert(reachOf(f).begin(), reachOf(f).end());
                if (owners[i].empty()) {
                    grouped = false;  // a drawn point of no face: measured point by point
                    break;
                }
                pulls[i].assign(c.begin(), c.end());
            }
        }
    }
    std::vector<std::vector<int>> groups;
    if (grouped) {
        // Points that may pull on the same drawn point never share a group (greedy colouring).
        std::vector<std::set<int>> clash(n);
        for (const auto& c : pulls)
            for (int a : c)
                for (int b : c)
                    if (a != b) clash[size_t(a)].insert(b);
        std::vector<int> colour(n, -1);
        for (size_t j = 0; j < n; ++j) {
            std::set<int> used;
            for (int k : clash[j])
                if (colour[size_t(k)] >= 0) used.insert(colour[size_t(k)]);
            int c = 0;
            while (used.count(c)) ++c;
            colour[j] = c;
            if (size_t(c) >= groups.size()) groups.resize(size_t(c) + 1);
            groups[size_t(c)].push_back(int(j));
        }
    } else {
        for (size_t j = 0; j < n; ++j) groups.push_back({int(j)});
        for (auto& c : pulls) {
            c.resize(n);
            for (size_t j = 0; j < n; ++j) c[j] = int(j);
        }
    }
    std::vector<int> groupOf(n, -1);
    for (size_t g = 0; g < groups.size(); ++g)
        for (int j : groups[g]) groupOf[size_t(j)] = int(g);
    for (size_t g = 0; g < groups.size(); ++g) {
        SubDNet moved = net;
        for (int j : groups[g]) moved.pts[size_t(freeIdx[size_t(j)])].x += h;
        std::vector<ON_3dPoint> pj;
        if (!regionPoints(moved, old, ids, &which, pj) || pj.size() != m) return false;
        for (size_t i = 0; i < m; ++i)
            for (int j : pulls[i])
                if (groupOf[size_t(j)] == int(g)) {
                    const double a = (pj[i].x - p0[i].x) / h;
                    if (a != 0) A[i].push_back({j, a});
                }
    }
    // Weighted normal equations, solved by Cholesky (a little damping so a point that pulls little stays put).
    std::vector<std::vector<double>> L(n, std::vector<double>(n, 0.0));
    auto factor = [&](const std::vector<double>& w) {
        std::vector<std::vector<double>> M(n, std::vector<double>(n, 0.0));
        for (size_t i = 0; i < m; ++i)
            for (const auto& [j, aj] : A[i]) {
                const double wa = w[i] * aj;
                for (const auto& [k, ak] : A[i]) M[size_t(j)][size_t(k)] += wa * ak;
            }
        double diag = 0;
        for (size_t j = 0; j < n; ++j) diag = std::max(diag, M[j][j]);
        for (size_t j = 0; j < n; ++j) M[j][j] += 1e-6 * diag;
        for (size_t j = 0; j < n; ++j) {
            double d = M[j][j];
            for (size_t k = 0; k < j; ++k) d -= L[j][k] * L[j][k];
            if (!(d > 0)) return false;
            L[j][j] = std::sqrt(d);
            for (size_t i = j + 1; i < n; ++i) {
                double v = M[i][j];
                for (size_t k = 0; k < j; ++k) v -= L[i][k] * L[j][k];
                L[i][j] = v / L[j][j];
            }
        }
        return true;
    };
    auto solve = [&](std::vector<double> b) {
        for (size_t i = 0; i < n; ++i) {
            for (size_t k = 0; k < i; ++k) b[i] -= L[i][k] * b[k];
            b[i] /= L[i][i];
        }
        for (size_t i = n; i-- > 0;) {
            for (size_t k = i + 1; k < n; ++k) b[i] -= L[k][i] * b[k];
            b[i] /= L[i][i];
        }
        return b;
    };
    // The cage's own mirror planes (through its points' box centre, square to x, y or z, when every point has its
    // partner): the fitted points are made symmetric again after each round, since the drawn points and their nearest
    // points on the old mesh are not quite (its triangles' diagonals), and the weighting below would let that grow.
    std::vector<std::pair<ON_Xform, std::vector<int>>> mirrors;  // per plane: each free point's partner (index into freeIdx)
    {
        ON_BoundingBox box;
        for (const auto& q : net.pts) box.Set(q, box.IsValid());
        const double eps = 1e-6 * std::max(box.Diagonal().Length(), 1e-9);
        for (int axis = 0; axis < 3; ++axis) {
            ON_3dVector nrm(0, 0, 0);
            nrm[axis] = 1;
            ON_Xform X;
            X.Mirror(box.Center(), nrm);
            if (!symmetryOf(net.pts, X, eps).symmetric) continue;
            std::vector<int> partner(n, -1);
            bool all = true;
            for (size_t j = 0; j < n && all; ++j) {
                ON_3dPoint q = net.pts[size_t(freeIdx[j])];
                q.Transform(X);
                for (size_t k = 0; k < n; ++k)
                    if (net.pts[size_t(freeIdx[k])].DistanceTo(q) <= eps) partner[j] = int(k);
                all = partner[j] >= 0;
            }
            if (all) mirrors.push_back({X, partner});
        }
    }
    std::vector<ON_3dPoint> x0(n);
    for (size_t j = 0; j < n; ++j) x0[j] = net.pts[size_t(freeIdx[j])];
    const Tris oldTris(subdSurfaceMesh(old, oldLevelsFor(old)));
    const double T = std::abs(thickness);
    SubDNet best = net;
    double before = 0, bestSpread = ON_DBL_MAX;
    std::vector<ON_3dPoint> p = p0;
    // Least squares first, then the weights moved towards the points farthest off (Lawson's rule), so the worst place
    // is pulled in rather than the average.
    std::vector<double> w(m, 1.0);
    for (int round = 0; round < 14; ++round) {
        std::vector<ON_3dVector> r(m);
        std::vector<double> e(m);
        double worst = 0;
        for (size_t i = 0; i < m; ++i) {
            ON_3dPoint q;
            ON_3dVector nn;
            const double d = oldTris.nearest(p[i], q, nn);
            if (perPoint ? (p[i] - q) * nn * thickness < 0 : nn * outward < 0) nn = -nn;  // the old surface's outside (the triangles' winding may be either way)
            r[i] = (q + thickness * nn) - p[i];
            e[i] = std::abs(d - T);
            worst = std::max(worst, e[i]);
        }
        if (round == 0) before = worst;
        if (worst < bestSpread) bestSpread = worst, best = net;
        if (round >= 3) {  // after three plain rounds
            double sum = 0;
            for (size_t i = 0; i < m; ++i) sum += w[i] * e[i];
            if (!(sum > 0)) break;
            for (size_t i = 0; i < m; ++i) w[i] = std::max(w[i] * e[i] / sum * double(m), 1e-6);
        }
        if (!factor(w)) break;
        std::vector<double> bx(n, 0.0), by(n, 0.0), bz(n, 0.0);
        for (size_t i = 0; i < m; ++i)
            for (const auto& [j, aj] : A[i]) {
                const double wa = w[i] * aj;
                bx[size_t(j)] += wa * r[i].x, by[size_t(j)] += wa * r[i].y, bz[size_t(j)] += wa * r[i].z;
            }
        const auto dx = solve(bx), dy = solve(by), dz = solve(bz);
        for (size_t j = 0; j < n; ++j) net.pts[size_t(freeIdx[j])] += ON_3dVector(dx[j], dy[j], dz[j]);
        for (const auto& [X, partner] : mirrors) {
            std::vector<ON_3dPoint> sym(n);
            for (size_t j = 0; j < n; ++j) {
                ON_3dPoint q = net.pts[size_t(freeIdx[size_t(partner[j])])];
                q.Transform(X);
                sym[j] = 0.5 * (net.pts[size_t(freeIdx[j])] + q);
            }
            for (size_t j = 0; j < n; ++j) net.pts[size_t(freeIdx[j])] = sym[j];
        }
        // The drawn points again (linear in the free points).
        for (size_t i = 0; i < m; ++i) {
            ON_3dVector d(0, 0, 0);
            for (const auto& [j, aj] : A[i]) d += aj * (net.pts[size_t(freeIdx[size_t(j)])] - x0[size_t(j)]);
            p[i] = p0[i] + d;
        }
    }
    {  // the last round's points
        double worst = 0;
        for (size_t i = 0; i < m; ++i) worst = std::max(worst, std::abs(oldTris.distance(p[i]) - T));
        if (worst < bestSpread) bestSpread = worst, best = net;
    }
    net = best;
    if (spreadOut) *spreadOut = bestSpread;
    return bestSpread < before;
}

}  // namespace

std::vector<int> thickenFaces(SubDNet& net, const ON_SubD& old, const std::vector<int>& faces, double thickness, OffsetMeasure* measured,
                              std::string* why)
{
    std::set<int> S(faces.begin(), faces.end());
    for (int f : S)
        if (f < 0 || size_t(f) >= net.faces.size()) return fail(why, "No face " + std::to_string(f) + "."), std::vector<int>{};
    if (S.empty()) return fail(why, "No faces to thicken."), std::vector<int>{};
    if (thickness == 0) return fail(why, "The thickness must not be 0."), std::vector<int>{};
    const LimitPoints L = limitPoints(old);
    if (L.p.size() != net.pts.size()) return fail(why, "The SubD's points could not be read."), std::vector<int>{};
    const SubDNet before = net;
    const std::vector<int> list(S.begin(), S.end());
    const std::vector<int> sides = extrudeFaceRegions(net, list, thickness, ON_3dVector::UnsetVector, why);
    if (sides.empty()) return sides;
    std::vector<char> free(net.pts.size(), 0);
    std::vector<ON_3dPoint> target(net.pts);
    for (int f : list) {
        const auto& F0 = before.faces[size_t(f)];
        const auto& F1 = net.faces[size_t(f)];
        for (size_t k = 0; k < F0.size() && k < F1.size(); ++k) {
            free[size_t(F1[k])] = 1;
            target[size_t(F1[k])] = L.p[size_t(F0[k])] + thickness * L.n[size_t(F0[k])];
        }
    }
    // The new top's rim creased: the top then keeps its own shape up to its edge and lies evenly the thickness off the
    // old surface (smooth into the side faces the fitted top bulged up to 11 % over the thickness near its rim; the
    // rim left where extrude puts it sagged to 75 %). intent op=smooth softens the rim afterwards when wanted.
    {
        std::map<std::pair<int, int>, int> uses;
        for (int f : list) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], F[(i + 1) % F.size()])];
        }
        for (const auto& [e, n] : uses)
            if (n == 1) net.creases.insert(e);
    }
    double miss = fitLimitPoints(net, target, free, 80, 1e-7 * sizeOf(net.pts));
    {
        std::set<unsigned> ids;
        for (int f : list) ids.insert(unsigned(f + 1));
        ON_3dVector out(0, 0, 0);  // the region's outside: its limit normals (thickness > 0 grows that way)
        for (int f : list) {
            const auto& F0 = before.faces[size_t(f)];
            const auto& F1 = net.faces[size_t(f)];
            for (size_t k = 0; k < F0.size() && k < F1.size(); ++k) out += L.n[size_t(F0[k])];
        }
        fitRegionOffset(net, old, ids, free, thickness, out, nullptr);
    }
    if (measured) {
        measured->fitMiss = miss;
        // The new surface over the region (the faces' own parts of the drawn mesh), measured to the old surface.
        auto made = subdOfNet(net, &old);
        if (made) {
            std::shared_ptr<const ON_Geometry> g(made.release());
            const auto shown = cachedSubDShown(g);
            const Tris oldTris(subdSurfaceMesh(old, oldLevelsFor(old)));
            // The region's faces as the new SubD numbers them (ids from 1 in the net's order).
            std::set<unsigned> ids;
            for (int f : list) ids.insert(unsigned(f + 1));
            std::set<int> verts;
            for (int i = 0; shown && i < shown->mesh.FaceCount() && i < int(shown->faceOwner.size()); ++i)
                if (ids.count(shown->faceOwner[size_t(i)])) {
                    const ON_MeshFace& mf = shown->mesh.m_F[i];
                    for (int k = 0; k < (mf.IsQuad() ? 4 : 3); ++k) verts.insert(mf.vi[k]);
                }
            std::vector<double> d;
            const int step = std::max(1, int(verts.size()) / 1500);
            int k = 0;
            for (int v : verts)
                if (k++ % step == 0) d.push_back(oldTris.distance(shown->mesh.Vertex(v)));
            measureInto(*measured, d);
        }
    }
    return sides;
}

namespace {

// The SubD subdivided once (Catmull-Clark: the same limit surface) and each face's children in its net: a face's
// children are the new faces with its face point (the average of its corners) as a corner. False when it cannot be.
bool subdividedOnce(const ON_SubD& s, std::unique_ptr<ON_SubD>& out, std::vector<std::vector<int>>& children)
{
    const SubDNet n0 = subdNet(s);
    auto fine = std::make_unique<ON_SubD>(s);
    if (!fine->GlobalSubdivide(1)) return false;
    fine->ClearLowerSubdivisionLevels(1);
    const SubDNet n1 = subdNet(*fine);
    const double eps = 1e-7 * std::max(sizeOf(n0.pts), 1e-9);
    // The new points by place (a grid of eps; a point near a cell's side is looked for in the cells round it).
    auto cell = [&](const ON_3dPoint& p) {
        return std::array<long long, 3>{std::llround(p.x / (4 * eps)), std::llround(p.y / (4 * eps)), std::llround(p.z / (4 * eps))};
    };
    std::map<std::array<long long, 3>, std::vector<int>> grid;
    for (size_t v = 0; v < n1.pts.size(); ++v) grid[cell(n1.pts[v])].push_back(int(v));
    std::vector<int> facePointOf(n1.pts.size(), -1);  // new point -> the old face whose face point it is
    for (size_t f = 0; f < n0.faces.size(); ++f) {
        const ON_3dPoint c = n0.center(int(f));
        const auto k = cell(c);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = grid.find({k[0] + dx, k[1] + dy, k[2] + dz});
                    if (it == grid.end()) continue;
                    for (int v : it->second)
                        if (n1.pts[size_t(v)].DistanceTo(c) <= eps) facePointOf[size_t(v)] = int(f);
                }
    }
    children.assign(n0.faces.size(), {});
    for (size_t g = 0; g < n1.faces.size(); ++g)
        for (int v : n1.faces[g])
            if (facePointOf[size_t(v)] >= 0) {
                children[size_t(facePointOf[size_t(v)])].push_back(int(g));
                break;
            }
    // Each n-sided face makes n children.
    for (size_t f = 0; f < n0.faces.size(); ++f)
        if (children[f].size() != n0.faces[f].size()) return false;
    out = std::move(fine);
    return true;
}

double unevenness(const OffsetMeasure& m, double t)
{
    if (!m.samples) return ON_DBL_MAX;
    const double a = std::abs(t);
    return std::max(std::abs(m.min - a), std::abs(m.max - a)) / a;
}

}  // namespace

EvenThicken thickenFacesEven(SubDNet& net, const ON_SubD& old, const std::vector<int>& faces, double thickness, OffsetMeasure* measured,
                             std::string* why, double evenWithin)
{
    EvenThicken r;
    r.facesBefore = r.facesAfter = int(subdNet(old).faces.size());
    SubDNet bestNet = net;
    OffsetMeasure best;
    std::string w;
    r.sides = thickenFaces(bestNet, old, faces, thickness, &best, &w);
    r.region = faces;
    if (r.sides.empty()) {
        if (why) *why = w;
        return r;
    }
    // Finer nets while the layer is uneven: the region's free points stay within what the fit over the whole region
    // takes (160), the SubD within 20000 faces.
    std::unique_ptr<ON_SubD> level;
    const ON_SubD* cur = &old;
    std::vector<std::vector<int>> descendants(size_t(r.facesBefore));  // each original face's faces at this level
    for (size_t f = 0; f < descendants.size(); ++f) descendants[f] = {int(f)};
    std::vector<int> region = faces;
    for (int k = 1; k <= 2 && unevenness(best, thickness) > evenWithin; ++k) {
        std::unique_ptr<ON_SubD> fine;
        std::vector<std::vector<int>> children;
        if (!subdividedOnce(*cur, fine, children)) break;
        std::vector<int> fineFaces;
        for (int f : region)
            if (f >= 0 && size_t(f) < children.size()) fineFaces.insert(fineFaces.end(), children[size_t(f)].begin(), children[size_t(f)].end());
        const SubDNet fineNet0 = subdNet(*fine);
        if (fineNet0.faces.size() > 20000) break;
        std::set<int> regionPts;
        for (int f : fineFaces) regionPts.insert(fineNet0.faces[size_t(f)].begin(), fineNet0.faces[size_t(f)].end());
        if (regionPts.size() > 160) break;
        for (auto& d : descendants) {
            std::vector<int> next;
            for (int f : d) next.insert(next.end(), children[size_t(f)].begin(), children[size_t(f)].end());
            d = std::move(next);
        }
        SubDNet fineNet = fineNet0;
        OffsetMeasure m;
        std::string fw;
        auto sides = thickenFaces(fineNet, *fine, fineFaces, thickness, &m, &fw);
        if (sides.empty()) break;
        level = std::move(fine);
        cur = level.get();
        region = fineFaces;
        if (unevenness(m, thickness) < unevenness(best, thickness)) {
            best = m, bestNet = std::move(fineNet), r.sides = std::move(sides), r.refined = k, r.region = fineFaces;
            r.facesAfter = int(fineNet0.faces.size());
            r.children = descendants;
            w = fw;
        }
    }
    net = std::move(bestNet);
    if (measured) *measured = best;
    if (why) *why = w;
    return r;
}

double smoothFaces(SubDNet& net, const std::vector<int>& faces, int rounds, std::string* why)
{
    std::set<int> S(faces.begin(), faces.end());
    if (S.empty()) return fail(why, "No faces to smooth."), -1.0;
    std::map<std::pair<int, int>, int> uses;
    for (int f : S) {
        if (f < 0 || size_t(f) >= net.faces.size()) return fail(why, "No face " + std::to_string(f) + "."), -1.0;
        const auto& F = net.faces[size_t(f)];
        for (size_t i = 0; i < F.size(); ++i) ++uses[SubDNet::key(F[i], F[(i + 1) % F.size()])];
    }
    std::set<int> rim, all;
    for (const auto& [e, n] : uses) {
        net.creases.erase(e);  // the region's edges smooth
        all.insert(e.first), all.insert(e.second);
        if (n == 1) rim.insert(e.first), rim.insert(e.second);
    }
    for (int v : all) net.corners.erase(v);
    std::vector<int> inner;
    for (int v : all)
        if (!rim.count(v)) inner.push_back(v);
    const std::vector<ON_3dPoint> was = net.pts;
    if (!inner.empty() && rounds > 0) {
        RelaxOptions o;
        o.strength = 0.5;
        o.iterations = rounds;
        o.rings = 0;
        o.preserveBoundary = true;
        o.tangential = false;
        relaxNet(net, inner, o);
    }
    double moved = 0;
    for (size_t i = 0; i < was.size(); ++i) moved = std::max(moved, was[i].DistanceTo(net.pts[i]));
    return moved;
}

int creaseEdges(SubDNet& net, const std::vector<std::pair<int, int>>& edges, bool on, double bevel, std::string* why)
{
    std::vector<std::pair<int, int>> inner;
    for (const auto& [a, b] : edges)
        if (net.facesOf(a, b).size() == 2) inner.push_back(SubDNet::key(a, b));
    if (inner.empty()) return fail(why, "No edges with a face on each side (open edges are always hard)."), 0;
    if (on && bevel > 0) {
        const std::vector<int> made = bevelEdges(net, inner, bevel / 2, 1, why);
        if (made.empty()) return 0;
        const std::set<int> strip(made.begin(), made.end());
        int n = 0;
        for (int f : made) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) {
                const int a = F[i], b = F[(i + 1) % F.size()];
                bool sideOfStrip = false;
                for (const auto& [g, place] : net.facesOf(a, b)) sideOfStrip = sideOfStrip || !strip.count(g);
                if (sideOfStrip && net.creases.insert(SubDNet::key(a, b)).second) ++n;
            }
        }
        return n;
    }
    int n = 0;
    for (const auto& e : inner) n += on ? int(net.creases.insert(e).second) : int(net.creases.erase(e));
    return n;
}

// ---- blocks --------------------------------------------------------------------------------------------------------

namespace {

// A point's place against one block: inside (> 0, how far to its nearest side, `onSide` that point) or outside (< 0,
// how far, `onSide` the block's nearest point).
double blockDepth(const Block& b, const ON_3dPoint& p, ON_3dPoint& onSide)
{
    if (!b.cylinder) {
        ON_3dPoint c(std::clamp(p.x, b.box.m_min.x, b.box.m_max.x), std::clamp(p.y, b.box.m_min.y, b.box.m_max.y), std::clamp(p.z, b.box.m_min.z, b.box.m_max.z));
        if (c.DistanceTo(p) > 0) {
            onSide = c;
            return -c.DistanceTo(p);
        }
        double best = ON_DBL_MAX;
        for (int a = 0; a < 3; ++a)
            for (int e = 0; e < 2; ++e) {
                const double d = e ? b.box.m_max[a] - p[a] : p[a] - b.box.m_min[a];
                if (d < best) {
                    best = d;
                    onSide = p;
                    onSide[a] = e ? b.box.m_max[a] : b.box.m_min[a];
                }
            }
        return best;
    }
    const int a = b.axis, u = (a + 1) % 3, v = (a + 2) % 3;
    const double cu = (b.box.m_min[u] + b.box.m_max[u]) / 2, cv = (b.box.m_min[v] + b.box.m_max[v]) / 2;
    const double du = p[u] - cu, dv = p[v] - cv, r = std::hypot(du, dv);
    const double lo = b.box.m_min[a], hi = b.box.m_max[a];
    auto radial = [&](double R) {
        ON_3dPoint q = p;
        if (r > 0) q[u] = cu + du / r * R, q[v] = cv + dv / r * R;
        else q[u] = cu + R;
        return q;
    };
    const bool inAxis = p[a] >= lo && p[a] <= hi;
    if (inAxis && r <= b.radius) {
        const double toSide = b.radius - r, toLo = p[a] - lo, toHi = hi - p[a];
        if (toSide <= toLo && toSide <= toHi) {
            onSide = radial(b.radius);
            return toSide;
        }
        onSide = p;
        onSide[a] = toLo < toHi ? lo : hi;
        return std::min(toLo, toHi);
    }
    ON_3dPoint q = r > b.radius ? radial(b.radius) : p;
    q[a] = std::clamp(p[a], lo, hi);
    onSide = q;
    return -q.DistanceTo(p);
}

}  // namespace

double blocksDistance(const std::vector<Block>& blocks, const ON_3dPoint& p, ON_3dPoint* nearest)
{
    double outside = ON_DBL_MAX;
    ON_3dPoint outAt = p;
    std::vector<std::pair<double, ON_3dPoint>> sides;  // inside some block: its nearest sides
    for (const Block& b : blocks) {
        ON_3dPoint q;
        const double d = blockDepth(b, p, q);
        if (d >= 0) sides.push_back({d, q});
        else if (-d < outside) outside = -d, outAt = q;
    }
    if (sides.empty()) {
        if (nearest) *nearest = outAt;
        return outside;
    }
    // Inside: the nearest side of a block it is in that no other block covers (the union's boundary).
    std::sort(sides.begin(), sides.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (const auto& [d, q] : sides) {
        bool covered = false;
        for (const Block& b : blocks) {
            ON_3dPoint t;
            if (blockDepth(b, q, t) > 1e-9 * (1 + std::abs(q.x) + std::abs(q.y) + std::abs(q.z))) covered = true;
        }
        if (!covered) {
            if (nearest) *nearest = q;
            return -d;
        }
    }
    if (nearest) *nearest = sides.back().second;
    return -sides.back().first;
}

BlocksFit fitNetToBlocks(SubDNet& net, const std::vector<Block>& blocks, bool fill, std::string* why)
{
    BlocksFit out;
    ON_BoundingBox all;
    for (const Block& b : blocks) all.Union(b.box);
    const double size = all.Diagonal().Length();
    const double tol = 1e-4 * size;
    auto worstOutside = [&](const SubDNet& n) {
        auto s = subdOfNet(n);
        if (!s) return ON_DBL_MAX;
        const ON_Mesh m = subdSurfaceMesh(*s, 2);
        double worst = 0;
        for (int i = 0; i < m.VertexCount(); ++i) worst = std::max(worst, blocksDistance(blocks, ON_3dPoint(m.m_V[i])));
        return worst;
    };
    out.outsideBefore = worstOutside(net);
    if (fill) {
        // The smooth surface stretched each way (about the blocks' middle) to span the blocks' box: a SubD's smooth
        // surface follows its net's affine changes exactly, so one step does it; what then lies past the blocks (a
        // concave corner) is pulled back in below.
        auto s = subdOfNet(net);
        if (!s) return fail(why, "The blocks' cage could not be made."), out;
        const ON_Mesh m = subdSurfaceMesh(*s, 2);
        ON_BoundingBox now;
        for (int i = 0; i < m.VertexCount(); ++i) now.Set(ON_3dPoint(m.m_V[i]), now.IsValid());
        if (now.IsValid()) {
            const ON_3dPoint c0 = now.Center(), c1 = all.Center();
            ON_3dVector k(1, 1, 1);
            for (int a = 0; a < 3; ++a)
                if (now.Diagonal()[a] > 0) k[a] = all.Diagonal()[a] / now.Diagonal()[a];
            for (auto& p : net.pts)
                for (int a = 0; a < 3; ++a) p[a] = c1[a] + (p[a] - c0[a]) * k[a];
            out.scale = k;
        }
    }
    // Limit points targeted: one outside pulled to the blocks' boundary (and an inset growing each round, so the surface
    // between the points comes inside too); with fill, one inside pushed out to it.
    SubDNet best = net;
    double bestOut = out.outsideBefore;
    // Each round: every place of the drawn surface past the blocks gives its nearest control point a pull back to the
    // blocks' boundary (the pulls a point gets averaged, the largest kept per direction); the points with pulls have
    // their limit points moved by them (a little more each round, so the surface between the points comes in too); the
    // others stay where they are (a face lying on a block's side is not moved).
    bestOut = worstOutside(net);
    best = net;
    for (int round = 0; round < 8 && bestOut > tol; ++round) {
        auto s = subdOfNet(net);
        if (!s) return fail(why, "The blocks' cage could not be made."), out;
        const LimitPoints L = limitPoints(*s);
        if (L.p.size() != net.pts.size()) break;
        std::vector<ON_3dVector> pull(L.p.size(), ON_3dVector::ZeroVector);
        std::vector<double> most(L.p.size(), 0);
        const ON_Mesh m = subdSurfaceMesh(*s, 2);
        for (int v = 0; v < m.VertexCount(); ++v) {
            const ON_3dPoint p(m.m_V[v]);
            ON_3dPoint q;
            const double d = blocksDistance(blocks, p, &q);
            if (d <= tol) continue;
            size_t near = 0;
            for (size_t k = 1; k < L.p.size(); ++k)
                if (L.p[k].DistanceTo(p) < L.p[near].DistanceTo(p)) near = k;
            if (d > most[near]) most[near] = d, pull[near] = q - p;
        }
        bool any = false;
        for (size_t k = 0; k < L.p.size(); ++k)
            any = any || most[k] > 0;
        if (!any) break;
        std::vector<ON_3dPoint> target = L.p;
        for (size_t k = 0; k < L.p.size(); ++k)
            if (most[k] > 0) target[k] = L.p[k] + 1.5 * pull[k];
        fitLimitPoints(net, target, std::vector<char>(net.pts.size(), 1), 60, 1e-7 * size);
        ++out.rounds;
        const double now = worstOutside(net);
        if (now < bestOut) best = net, bestOut = now;
        if (now <= tol) break;
    }
    net = best;
    out.outsideAfter = bestOut;
    return out;
}

SubDNet blocksNet(const std::vector<Block>& blocks, int segments, std::string* why)
{
    SubDNet net;
    if (blocks.empty()) return fail(why, "Give at least one block."), net;
    segments = std::clamp(segments, 1, 16);
    ON_BoundingBox all;
    for (const Block& b : blocks) {
        if (!b.box.IsValid() || b.box.Diagonal().MinimumCoordinate() <= 0)
            return fail(why, "A block has no size (each needs a length along x, y and z)."), net;
        all.Union(b.box);
    }
    const double eps = 1e-7 * all.Diagonal().Length();
    std::vector<double> lines[3];
    for (const Block& b : blocks)
        for (int a = 0; a < 3; ++a) {
            const int seg = b.cylinder && a != b.axis ? std::max(2, segments) : segments;
            for (int k = 0; k <= seg; ++k) lines[a].push_back(b.box.m_min[a] + (b.box.m_max[a] - b.box.m_min[a]) * k / seg);
        }
    for (auto& l : lines) {
        std::sort(l.begin(), l.end());
        std::vector<double> u;
        for (double v : l)
            if (u.empty() || v - u.back() > eps) u.push_back(v);
        l = u;
    }
    const int nx = int(lines[0].size()) - 1, ny = int(lines[1].size()) - 1, nz = int(lines[2].size()) - 1;
    if (double(nx) * ny * nz > 300000) return fail(why, "Too many blocks or segments (the cage would be too fine)."), net;
    auto cellIn = [&](int i, int j, int k) {
        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) return false;
        const ON_3dPoint c((lines[0][size_t(i)] + lines[0][size_t(i) + 1]) / 2, (lines[1][size_t(j)] + lines[1][size_t(j) + 1]) / 2,
                           (lines[2][size_t(k)] + lines[2][size_t(k) + 1]) / 2);
        for (const Block& b : blocks)
            if (b.box.IsPointIn(c, true)) return true;
        return false;
    };
    std::map<std::array<int, 3>, int> index;
    auto point = [&](int i, int j, int k) {
        const std::array<int, 3> key{i, j, k};
        if (const auto it = index.find(key); it != index.end()) return it->second;
        net.pts.push_back(ON_3dPoint(lines[0][size_t(i)], lines[1][size_t(j)], lines[2][size_t(k)]));
        index[key] = int(net.pts.size()) - 1;
        return int(net.pts.size()) - 1;
    };
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j)
            for (int k = 0; k < nz; ++k) {
                if (!cellIn(i, j, k)) continue;
                // Each side whose neighbour is outside: a face, its corners anticlockwise seen from outside.
                if (!cellIn(i - 1, j, k)) net.faces.push_back({point(i, j, k), point(i, j, k + 1), point(i, j + 1, k + 1), point(i, j + 1, k)});
                if (!cellIn(i + 1, j, k)) net.faces.push_back({point(i + 1, j, k), point(i + 1, j + 1, k), point(i + 1, j + 1, k + 1), point(i + 1, j, k + 1)});
                if (!cellIn(i, j - 1, k)) net.faces.push_back({point(i, j, k), point(i + 1, j, k), point(i + 1, j, k + 1), point(i, j, k + 1)});
                if (!cellIn(i, j + 1, k)) net.faces.push_back({point(i, j + 1, k), point(i, j + 1, k + 1), point(i + 1, j + 1, k + 1), point(i + 1, j + 1, k)});
                if (!cellIn(i, j, k - 1)) net.faces.push_back({point(i, j, k), point(i, j + 1, k), point(i + 1, j + 1, k), point(i + 1, j, k)});
                if (!cellIn(i, j, k + 1)) net.faces.push_back({point(i, j, k + 1), point(i + 1, j, k + 1), point(i + 1, j + 1, k + 1), point(i, j + 1, k + 1)});
            }
    if (net.faces.empty()) return fail(why, "The blocks make no solid."), net;
    for (const auto& [e, n] : net.edges())
        if (n != 2) {
            net = {};
            return fail(why, "Two blocks meet only along an edge (or at a corner): overlap them, or move them apart."), net;
        }
    // One piece?
    {
        std::vector<int> part(net.pts.size(), -1);
        std::map<int, std::vector<int>> nb;
        for (const auto& [e, n] : net.edges()) nb[e.first].push_back(e.second), nb[e.second].push_back(e.first);
        int pieces = 0;
        for (size_t v = 0; v < net.pts.size(); ++v) {
            if (part[v] >= 0) continue;
            ++pieces;
            std::vector<int> todo{int(v)};
            part[v] = pieces;
            while (!todo.empty()) {
                const int x = todo.back();
                todo.pop_back();
                for (int y : nb[x])
                    if (part[size_t(y)] < 0) part[size_t(y)] = pieces, todo.push_back(y);
            }
        }
        if (pieces > 1) {
            net = {};
            return fail(why, "The blocks make " + std::to_string(pieces) + " separate pieces: overlap them so they make one."), net;
        }
    }
    // Cylinders round in section: their side's points (not on another block) pulled onto the radius.
    for (size_t bi = 0; bi < blocks.size(); ++bi) {
        const Block& b = blocks[bi];
        if (!b.cylinder) continue;
        const int u = (b.axis + 1) % 3, v = (b.axis + 2) % 3;
        for (ON_3dPoint& p : net.pts) {
            if (p[b.axis] < b.box.m_min[b.axis] - eps || p[b.axis] > b.box.m_max[b.axis] + eps) continue;
            const double du = p[u] - b.centre[u], dv = p[v] - b.centre[v];
            if (std::max(std::fabs(du), std::fabs(dv)) < b.radius - eps) continue;  // inside the section
            if (std::max(std::fabs(du), std::fabs(dv)) > b.radius + eps) continue;  // not on its side
            bool shared = false;
            for (size_t oj = 0; oj < blocks.size() && !shared; ++oj) {
                if (oj == bi) continue;
                ON_BoundingBox ob = blocks[oj].box;
                ob.m_min -= ON_3dVector(eps, eps, eps), ob.m_max += ON_3dVector(eps, eps, eps);
                shared = ob.IsPointIn(p);
            }
            if (shared) continue;
            const double r = std::hypot(du, dv);
            if (r <= eps) continue;
            p[u] = b.centre[u] + du * b.radius / r;
            p[v] = b.centre[v] + dv * b.radius / r;
        }
    }
    return net;
}

// ---- grow and bridge -----------------------------------------------------------------------------------------------

ON_3dPoint facesCentre(const SubDNet& net, const std::vector<int>& faces)
{
    std::set<int> pts;
    for (int f : faces) pts.insert(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
    ON_3dPoint c(0, 0, 0);
    for (int v : pts) c += net.pts[size_t(v)];
    return pts.empty() ? c : c / double(pts.size());
}

ON_3dVector facesNormal(const SubDNet& net, const std::vector<int>& faces)
{
    ON_3dVector n(0, 0, 0);
    for (int f : faces) n += net.normal(f);
    n.Unitize();
    return n;
}

std::vector<int> growFaces(SubDNet& net, const std::vector<int>& faceList, std::vector<ON_3dPoint> path, int steps, double endScale,
                           double twist, ON_3dPoint* endCentre, std::string* why)
{
    std::vector<int> faces(faceList);
    std::sort(faces.begin(), faces.end());
    faces.erase(std::unique(faces.begin(), faces.end()), faces.end());
    for (int f : faces)
        if (f < 0 || size_t(f) >= net.faces.size()) return fail(why, "No face " + std::to_string(f) + "."), std::vector<int>{};
    if (faces.empty()) return fail(why, "No faces to grow."), std::vector<int>{};
    if (faceRegions(net, faces).size() != 1) return fail(why, "The faces must make one region (joined edge to edge)."), std::vector<int>{};
    if (path.size() < 2) return fail(why, "The path needs at least two points."), std::vector<int>{};
    if (endScale <= 0) return fail(why, "scale must be more than 0."), std::vector<int>{};
    steps = std::clamp(steps, 1, 64);
    const ON_3dPoint c0 = facesCentre(net, faces);
    const ON_3dVector n0 = facesNormal(net, faces);
    const ON_3dVector shift = c0 - path.front();
    for (auto& p : path) p += shift;
    // Even steps along the path's length.
    std::vector<double> at{0};
    for (size_t i = 1; i < path.size(); ++i) at.push_back(at.back() + path[i].DistanceTo(path[i - 1]));
    if (at.back() <= 0) return fail(why, "The path has no length."), std::vector<int>{};
    std::vector<ON_3dPoint> q;
    for (int i = 0; i <= steps; ++i) {
        const double s = at.back() * i / steps;
        size_t k = 1;
        while (k + 1 < at.size() && at[k] < s) ++k;
        const double t = at[k] > at[k - 1] ? (s - at[k - 1]) / (at[k] - at[k - 1]) : 0;
        q.push_back(path[k - 1] + std::clamp(t, 0.0, 1.0) * (path[k] - path[k - 1]));
    }
    std::vector<ON_3dVector> tan(q.size());
    for (size_t i = 0; i < q.size(); ++i) {
        tan[i] = q[std::min(i + 1, q.size() - 1)] - q[i > 0 ? i - 1 : 0];
        tan[i].Unitize();
    }
    std::vector<int> made;
    ON_3dVector prev = n0;
    for (int i = 1; i <= steps; ++i) {
        const auto sides = extrudeFaceRegions(net, faces, 0, q[size_t(i)] - q[size_t(i) - 1], why);
        if (sides.empty()) return {};
        made.insert(made.end(), sides.begin(), sides.end());
        ON_Xform turn = ON_Xform::IdentityTransformation;
        const ON_3dVector to = tan[size_t(i)];
        if (prev.IsValid() && to.IsValid() && !prev.IsZero() && !to.IsZero()) {
            const double cosA = std::clamp(prev * to, -1.0, 1.0);
            ON_3dVector axis = ON_CrossProduct(prev, to);
            if (axis.Unitize()) turn.Rotation(std::acos(cosA), axis, q[size_t(i)]);
        }
        ON_Xform tw = ON_Xform::IdentityTransformation;
        if (twist != 0 && to.IsValid() && !to.IsZero()) tw.Rotation(twist / steps * ON_PI / 180, to, q[size_t(i)]);
        const double s0 = 1 + (endScale - 1) * (i - 1) / steps, s1 = 1 + (endScale - 1) * i / steps;
        const ON_Xform sc = ON_Xform::ScaleTransformation(q[size_t(i)], s1 / s0);
        const ON_Xform all = sc * tw * turn;
        std::set<int> top;
        for (int f : faces) top.insert(net.faces[size_t(f)].begin(), net.faces[size_t(f)].end());
        for (int v : top) net.pts[size_t(v)].Transform(all);
        prev = to;
    }
    if (endCentre) *endCentre = q.back();
    return made;
}

std::vector<int> bridgeRegions(SubDNet& net, const std::vector<int>& a, const std::vector<int>& b, int segments, std::string* why)
{
    const std::set<int> A(a.begin(), a.end()), B(b.begin(), b.end());
    if (A.empty() || B.empty()) return fail(why, "Give two groups of faces to bridge."), std::vector<int>{};
    for (int f : A)
        if (B.count(f)) return fail(why, "The two groups share face " + std::to_string(f) + "."), std::vector<int>{};
    for (const auto* S : {&A, &B})
        for (int f : *S)
            if (f < 0 || size_t(f) >= net.faces.size()) return fail(why, "No face " + std::to_string(f) + "."), std::vector<int>{};
    // Facing each other (or at least not side by side facing the same way).
    {
        const ON_3dPoint ca = facesCentre(net, a), cb = facesCentre(net, b);
        const ON_3dVector na = facesNormal(net, a), nb = facesNormal(net, b);
        const ON_3dVector d = cb - ca;
        const double apart = d.Length();
        if (apart > 0 && na * nb > 0.9 && std::fabs(d * na) < 0.1 * apart)
            return fail(why, "The two groups lie side by side facing the same way: a bridge would fold over itself. Bridge faces "
                             "that face each other (grow both first)."),
                   std::vector<int>{};
    }
    auto rimOf = [&](const std::set<int>& S) {
        std::vector<std::pair<int, int>> around;
        for (int f : S) {
            const auto& F = net.faces[size_t(f)];
            for (size_t i = 0; i < F.size(); ++i) {
                const int x = F[i], y = F[(i + 1) % F.size()];
                bool inside = false;
                for (const auto& [g, place] : net.facesOf(x, y))
                    if (g != f && S.count(g)) inside = true;
                if (!inside) around.push_back({x, y});
            }
        }
        return around;
    };
    const auto rimA = rimOf(A), rimB = rimOf(B);
    std::vector<std::vector<int>> kept;
    for (size_t f = 0; f < net.faces.size(); ++f)
        if (!A.count(int(f)) && !B.count(int(f))) kept.push_back(net.faces[f]);
    net.faces = std::move(kept);
    const auto ca = openEdgeChains(net, rimA, why), cb = openEdgeChains(net, rimB, why);
    if (ca.size() != 1 || cb.size() != 1)
        return fail(why, "Each group must leave one opening when taken out (one region with no holes in it)."), std::vector<int>{};
    // Card 35L-B (docs/commands/ai_modeling_logic.md): only openings with the same number of points join with four-sided
    // faces; refused before anything is made, saying what to take out instead.
    if (ca[0].pts.size() != cb[0].pts.size())
        return fail(why, "Not bridged: " + bridgeCountAdvice(int(ca[0].pts.size()), int(cb[0].pts.size())) + "."), std::vector<int>{};
    auto made = bridgeChains(net, ca[0], cb[0], std::clamp(segments, 1, 32), why);
    if (made.empty()) return made;
    net.compact();
    return made;
}

}  // namespace dn
