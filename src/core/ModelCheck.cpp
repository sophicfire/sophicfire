// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "ModelCheck.h"
#include "core/MeshHealth.h"  // card 54C
#include "core/QuadRemesh.h"  // meshForRemesh
#include "core/arch/ArchIntent.h"  // card 37E: clashes in check building
#include "core/arch/ArchObject.h"
#include "core/arch/ArchFit.h"  // card 65A: style_fit kind=arch
#include "core/JewelryFit.h"   // card 66A: style_fit kind=jewelry
#include "core/JewelryStyle.h"
#include "core/arch/ArchStyleLookup.h"  // card 65G: what moves a missed measure

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <mutex>
#include <queue>
#include <set>
#include <sstream>

#include "core/Boolean.h"
#include "core/Check.h"
#include "core/Clash.h"
#include "core/ClosestBetween.h"
#include "core/CurveMath.h"
#include "core/Document.h"
#include "core/FitDeviation.h"  // card FIT-C
#include "core/FormStyle.h"
#include "core/StyleFit.h"
#include "core/Measure.h"
#include "core/PointDeviation.h"
#include "core/Meshing.h"
#include "core/MirrorPlane.h"
#include "core/MoreIntersect.h"
#include "core/Openings.h"
#include "core/Sdf.h"
#include "core/SubD.h"
#include "core/SdfNurbs.h"
#include "core/Thickness.h"
#include "core/Units.h"
#include "core/ViewImages.h"

namespace dn {

namespace {

std::string fmt(double v)
{
    std::ostringstream s;
    s.precision(6);
    s << sig6(v);
    return s.str();
}
std::string fmt(const ON_3dPoint& p) { return "[" + fmt(p.x) + ", " + fmt(p.y) + ", " + fmt(p.z) + "]"; }

std::string lower(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The object as something the measuring code takes: an extrusion as its polysurface (kept in `holder`).
std::shared_ptr<const ON_Geometry> measurable(const Object& o)
{
    if (const auto* x = ON_Extrusion::Cast(o.geometry.get())) {
        std::shared_ptr<ON_Brep> b(x->BrepForm());
        if (b) return b;
    }
    return o.geometry;
}

bool isSolidKind(const ON_Geometry& g)
{
    return ON_Brep::Cast(&g) || ON_Mesh::Cast(&g) || ON_SubD::Cast(&g) || ON_Surface::Cast(&g) || ON_Extrusion::Cast(&g);
}

bool closedOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return b->IsSolid();
    if (const auto* m = ON_Mesh::Cast(&g)) {
        // Batch 33C: by the mesh's topology, as MeshRepair and the open-edge count read it (no edge with one face).
        if (m->FaceCount() == 0) return false;
        const ON_MeshTopology& t = m->Topology();
        for (int i = 0; i < t.m_tope.Count(); ++i)
            if (t.m_tope[i].m_topf_count < 2) return false;
        return true;
    }
    if (const auto* s = ON_SubD::Cast(&g)) return s->IsSolid();
    return false;
}

// Open (naked) edges and a point on the first of them.
int openEdges(const ON_Geometry& g, ON_3dPoint* where)
{
    int n = 0;
    if (const auto* b = ON_Brep::Cast(&g)) {
        for (int i = 0; i < b->m_E.Count(); ++i)
            if (b->m_E[i].m_ti.Count() == 1) {
                if (!n++ && where) *where = b->m_E[i].PointAt(b->m_E[i].Domain().Mid());
            }
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        const ON_MeshTopology& t = m->Topology();
        for (int i = 0; i < t.m_tope.Count(); ++i)
            if (t.m_tope[i].m_topf_count == 1) {
                if (!n++ && where) {
                    const ON_3dPoint a = t.m_topv[t.m_tope[i].m_topvi[0]].m_vi ? m->Vertex(t.m_topv[t.m_tope[i].m_topvi[0]].m_vi[0]) : ON_3dPoint::Origin;
                    const ON_3dPoint c = t.m_topv[t.m_tope[i].m_topvi[1]].m_vi ? m->Vertex(t.m_topv[t.m_tope[i].m_topvi[1]].m_vi[0]) : a;
                    *where = (a + c) / 2;
                }
            }
    }
    return n;
}

// ---- Triangles: a grid for the nearest point --------------------------------------------------------------------

struct Tri {
    ON_3dPoint a, b, c;
};

void addTriangles(const DisplayMesh& m, std::vector<Tri>& out)
{
    for (const auto& f : m.faces) {
        out.push_back({m.vertices[size_t(f[0])], m.vertices[size_t(f[1])], m.vertices[size_t(f[2])]});
        if (f[2] != f[3]) out.push_back({m.vertices[size_t(f[0])], m.vertices[size_t(f[2])], m.vertices[size_t(f[3])]});
    }
}

// The point of triangle t nearest p (Ericson, Real-Time Collision Detection, 5.1.5).
ON_3dPoint nearestOnTriangle(const ON_3dPoint& p, const Tri& t)
{
    const ON_3dVector ab = t.b - t.a, ac = t.c - t.a, ap = p - t.a;
    const double d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0) return t.a;
    const ON_3dVector bp = p - t.b;
    const double d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3) return t.b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) return t.a + (d1 / (d1 - d3)) * ab;
    const ON_3dVector cp = p - t.c;
    const double d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6) return t.c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) return t.a + (d2 / (d2 - d6)) * ac;
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return t.b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (t.c - t.b);
    const double den = 1 / (va + vb + vc);
    return t.a + ab * (vb * den) + ac * (vc * den);
}

struct TriGrid {
    std::vector<Tri> tris;
    ON_BoundingBox box;
    double cell = 1;
    int n[3] = {1, 1, 1};
    std::vector<std::vector<int>> cells;

    explicit TriGrid(std::vector<Tri> t) : tris(std::move(t))
    {
        for (const Tri& x : tris) box.Set(x.a, true), box.Set(x.b, true), box.Set(x.c, true);
        if (tris.empty()) return;
        const ON_3dVector d = box.Diagonal();
        const double extent = std::max({d.x, d.y, d.z, 1e-9});
        // About as many cells as triangles, at most 64 a side.
        cell = std::max(extent / 64, std::cbrt(std::max(d.x, extent * 1e-3) * std::max(d.y, extent * 1e-3) * std::max(d.z, extent * 1e-3) /
                                                 double(std::max<size_t>(tris.size(), 1))));
        for (int i = 0; i < 3; ++i) n[i] = std::clamp(int(std::ceil(d[i] / cell)) + 1, 1, 66);
        cells.resize(size_t(n[0]) * size_t(n[1]) * size_t(n[2]));
        for (size_t k = 0; k < tris.size(); ++k) {
            ON_BoundingBox tb;
            tb.Set(tris[k].a, false), tb.Set(tris[k].b, true), tb.Set(tris[k].c, true);
            int lo[3], hi[3];
            for (int i = 0; i < 3; ++i) lo[i] = index(tb.m_min[i], i), hi[i] = index(tb.m_max[i], i);
            for (int x = lo[0]; x <= hi[0]; ++x)
                for (int y = lo[1]; y <= hi[1]; ++y)
                    for (int z = lo[2]; z <= hi[2]; ++z) cells[at(x, y, z)].push_back(int(k));
        }
    }
    int index(double v, int axis) const { return std::clamp(int(std::floor((v - box.m_min[axis]) / cell)), 0, n[axis] - 1); }
    size_t at(int x, int y, int z) const { return (size_t(x) * size_t(n[1]) + size_t(y)) * size_t(n[2]) + size_t(z); }

    // The distance from p to the nearest triangle, and that point.
    double nearest(const ON_3dPoint& p, ON_3dPoint* where) const
    {
        double best = std::numeric_limits<double>::infinity();
        if (tris.empty()) return best;
        int c[3];
        for (int i = 0; i < 3; ++i) c[i] = index(p[i], i);
        // Outside the grid: how far to its box (cells from the clamped one are at least that far).
        const double outside = box.MinimumDistanceTo(p);
        const int most = std::max({n[0], n[1], n[2]});
        for (int r = 0; r <= most; ++r) {
            // Every cell in ring r is at least (r - 1) cells away from p (beyond the box's distance).
            if (std::isfinite(best) && (r - 1) * cell + outside > best) break;
            for (int x = c[0] - r; x <= c[0] + r; ++x)
                for (int y = c[1] - r; y <= c[1] + r; ++y)
                    for (int z = c[2] - r; z <= c[2] + r; ++z) {
                        if (std::max({std::abs(x - c[0]), std::abs(y - c[1]), std::abs(z - c[2])}) != r) continue;
                        if (x < 0 || y < 0 || z < 0 || x >= n[0] || y >= n[1] || z >= n[2]) continue;
                        for (int k : cells[at(x, y, z)]) {
                            const ON_3dPoint q = nearestOnTriangle(p, tris[size_t(k)]);
                            const double d = q.DistanceTo(p);
                            if (d < best) {
                                best = d;
                                if (where) *where = q;
                            }
                        }
                    }
        }
        return best;
    }
};

// The objects' display meshes' triangles (their accuracy: the largest display deviation of a surface among them).
std::vector<Tri> trianglesOf(const std::vector<std::shared_ptr<const ON_Geometry>>& gs, double* deviation)
{
    std::vector<Tri> out;
    for (const auto& g : gs) {
        const auto m = cachedMesh(g);
        if (!m) continue;
        addTriangles(*m, out);
        if (deviation && !ON_Mesh::Cast(g.get())) *deviation = std::max(*deviation, displaySettings(*g).maxDeviation);
    }
    return out;
}

// ---- Capacity (batch 33C) ----------------------------------------------------------------------------------------
// What a container standing upright (+Z up) holds when filled until it spills: a voxel grid over the object's box (one
// cell of air round it), each cell's spill level found by a priority flood from the outside (the lowest level water in
// it could rise to before it finds a way out over the walls), and the water in each column measured on the exact heights
// where a vertical ray through the column's middle enters and leaves the object.
struct CapacityResult {
    bool measured = false;
    std::string why;
    double volume = 0, level = 0;
    ON_3dPoint at = ON_3dPoint::UnsetPoint;  // a point in the deepest filled column, at the bottom of its water
    double cell = 0;
};

CapacityResult capacityOf(const ON_Geometry& g, double tol)
{
    CapacityResult res;
    ON_Mesh mesh;
    if (const auto* b = ON_Brep::Cast(&g)) {
        if (!b->IsSolid()) return res.why = "not closed: a container is measured as a closed solid (its walls and floor)", res;
        MeshSettings ms = meshQuality(*b, 2);
        ms.maxDeviation = std::min(ms.maxDeviation > 0 ? ms.maxDeviation : 1e300, std::max(1e-4 * b->BoundingBox().Diagonal().Length(), tol));
        mesh = closedMesh(*b, ms);
    } else if (const auto* m = ON_Mesh::Cast(&g)) {
        if (!closedOf(*m)) return res.why = "not closed: a container is measured as a closed solid (its walls and floor)", res;
        mesh = *m;
    } else if (const auto* sd = ON_SubD::Cast(&g)) {
        if (!sd->IsSolid()) return res.why = "not closed: a container is measured as a closed solid (its walls and floor)", res;
        mesh = subdSurfaceMesh(*sd, sd->FaceCount() > 4000 ? 2 : 3);
    } else {
        return res.why = "capacity is measured on closed polysurfaces, meshes and SubD", res;
    }
    std::vector<Tri> tris;
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        tris.push_back({mesh.Vertex(F.vi[0]), mesh.Vertex(F.vi[1]), mesh.Vertex(F.vi[2])});
        if (F.IsQuad()) tris.push_back({mesh.Vertex(F.vi[0]), mesh.Vertex(F.vi[2]), mesh.Vertex(F.vi[3])});
    }
    if (tris.empty()) return res.why = "it could not be meshed", res;
    ON_BoundingBox box;
    for (const Tri& t : tris) box.Set(t.a, true), box.Set(t.b, true), box.Set(t.c, true);
    const ON_3dVector size = box.m_max - box.m_min;
    // Cells: about 140 across the largest side, at most about 3 million in all.
    double h = std::max({size.x, size.y, size.z}) / 140;
    auto cellsFor = [&](double c) { return (size.x / c + 3) * (size.y / c + 3) * (size.z / c + 3); };
    while (cellsFor(h) > 3e6) h *= 1.15;
    if (!(h > 0)) return res.why = "it has no size", res;
    const int nx = int(std::ceil(size.x / h)) + 2, ny = int(std::ceil(size.y / h)) + 2, nz = int(std::ceil(size.z / h)) + 2;
    const ON_3dPoint o = box.m_min - ON_3dVector(h, h, h);  // one cell of air all round
    res.cell = h;
    // Triangles by the columns their XY box covers.
    std::vector<std::vector<int>> col(size_t(nx) * size_t(ny));
    for (size_t k = 0; k < tris.size(); ++k) {
        const Tri& t = tris[k];
        const double x0 = std::min({t.a.x, t.b.x, t.c.x}), x1 = std::max({t.a.x, t.b.x, t.c.x});
        const double y0 = std::min({t.a.y, t.b.y, t.c.y}), y1 = std::max({t.a.y, t.b.y, t.c.y});
        const int i0 = std::max(0, int(std::floor((x0 - o.x) / h - 0.5))), i1 = std::min(nx - 1, int(std::ceil((x1 - o.x) / h - 0.5)));
        const int j0 = std::max(0, int(std::floor((y0 - o.y) / h - 0.5))), j1 = std::min(ny - 1, int(std::ceil((y1 - o.y) / h - 0.5)));
        for (int i = i0; i <= i1; ++i)
            for (int j = j0; j <= j1; ++j) col[size_t(i) * size_t(ny) + size_t(j)].push_back(int(k));
    }
    // Per column: where the vertical line through its middle is inside (pairs of crossings, bottom up).
    std::vector<std::vector<std::pair<double, double>>> inside(col.size());
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const size_t c = size_t(i) * size_t(ny) + size_t(j);
            // Nudged off the grid's exact lines, so a column does not run along a mesh edge.
            const double x = o.x + (i + 0.5) * h + 1e-7 * h, y = o.y + (j + 0.5) * h + 3e-7 * h;
            std::vector<double> zs;
            for (int k : col[c]) {
                const Tri& t = tris[size_t(k)];
                const double d = (t.b.x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (t.b.y - t.a.y);
                if (std::fabs(d) < 1e-300) continue;
                const double u = ((x - t.a.x) * (t.c.y - t.a.y) - (t.c.x - t.a.x) * (y - t.a.y)) / d;
                const double v = ((t.b.x - t.a.x) * (y - t.a.y) - (x - t.a.x) * (t.b.y - t.a.y)) / d;
                if (u < 0 || v < 0 || u + v > 1) continue;
                zs.push_back(t.a.z + u * (t.b.z - t.a.z) + v * (t.c.z - t.a.z));
            }
            std::sort(zs.begin(), zs.end());
            std::vector<double> z;  // a crossing found twice (on an edge shared by two triangles) counts once
            for (double v : zs)
                if (z.empty() || v - z.back() > 1e-9 * (1 + std::fabs(v))) z.push_back(v);
            for (size_t k = 0; k + 1 < z.size(); k += 2) inside[c].push_back({z[k], z[k + 1]});
        }
    auto at = [&](int i, int j, int k) { return (size_t(i) * size_t(ny) + size_t(j)) * size_t(nz) + size_t(k); };
    const size_t total = size_t(nx) * size_t(ny) * size_t(nz);
    std::vector<char> solid(total, 0);
    std::vector<double> pass(total, 0);  // the height water must reach to pass through the cell
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const auto& in = inside[size_t(i) * size_t(ny) + size_t(j)];
            for (int k = 0; k < nz; ++k) {
                const double zc = o.z + (k + 0.5) * h, zb = o.z + k * h;
                double below = -1e300;  // the top of the material under the cell's middle in this column
                bool s = false;
                for (const auto& [a, b] : in) {
                    if (zc >= a && zc <= b) s = true;
                    if (b <= zc) below = std::max(below, b);
                }
                solid[at(i, j, k)] = s;
                // On the material right under it (within the cell below): the material's exact top; else the cell's bottom.
                pass[at(i, j, k)] = below > zb - h ? below : zb;
            }
        }
    // The priority flood from the cells on the grid's outside.
    std::vector<double> spill(total, 1e300);
    using Item = std::pair<double, size_t>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> q;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j)
            for (int k = 0; k < nz; ++k)
                if (i == 0 || j == 0 || k == 0 || i == nx - 1 || j == ny - 1 || k == nz - 1) {
                    const size_t c = at(i, j, k);
                    if (solid[c]) continue;
                    spill[c] = pass[c];
                    q.push({spill[c], c});
                }
    while (!q.empty()) {
        const auto [lv, c] = q.top();
        q.pop();
        if (lv > spill[c]) continue;
        const int k = int(c % size_t(nz)), j = int((c / size_t(nz)) % size_t(ny)), i = int(c / (size_t(nz) * size_t(ny)));
        const int d[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const auto& e : d) {
            const int a = i + e[0], b = j + e[1], z = k + e[2];
            if (a < 0 || b < 0 || z < 0 || a >= nx || b >= ny || z >= nz) continue;
            const size_t n = at(a, b, z);
            if (solid[n]) continue;
            const double nl = std::max(lv, pass[n]);
            if (nl < spill[n]) {
                spill[n] = nl;
                q.push({nl, n});
            }
        }
    }
    // The water: in each column, each stretch of air from a floor up, to its spill level.
    double vol = 0, deepest = 0;
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j) {
            const auto& in = inside[size_t(i) * size_t(ny) + size_t(j)];
            for (size_t m = 0; m < in.size(); ++m) {
                // The air from the top of each stretch of material up to the next one (above the last: up to the sky, as
                // in a cup; its spill level says how high the walls round it hold water).
                const double floor = in[m].second, ceiling = m + 1 < in.size() ? in[m + 1].first : 1e300;
                const int k = std::clamp(int(std::floor((floor - o.z) / h + 0.5)), 0, nz - 1);  // the first cell above the floor
                const size_t c = at(i, j, k);
                if (solid[c] || spill[c] >= 1e299) continue;
                const double water = std::clamp(spill[c], floor, ceiling) - floor;
                if (water <= tol) continue;
                vol += water * h * h;
                if (water > deepest) {
                    deepest = water;
                    res.level = std::clamp(spill[c], floor, ceiling);
                    res.at = ON_3dPoint(o.x + (i + 0.5) * h, o.y + (j + 0.5) * h, floor);
                }
            }
        }
    res.measured = true;
    res.volume = vol;
    return res;
}

// ---- Rows ---------------------------------------------------------------------------------------------------------

struct Out {
    Info results = Info::listOf({});
    std::vector<std::string> failed;
    int passed = 0, total = 0;
    void add(Info row, bool pass, const std::string& failLine)
    {
        row.set("pass", Info::of(pass));
        results.list.push_back(std::move(row));
        ++total;
        if (pass) ++passed;
        else failed.push_back(failLine);
    }
};

Info row(const char* check, ObjectId id)
{
    Info r = Info::mapOf();
    r.set("check", Info::of(check));
    r.set("id", Info::of(double(id)));
    return r;
}

std::string objName(ObjectId id) { return "object " + std::to_string(id); }

// ---- Clearance ----------------------------------------------------------------------------------------------------

// Card 39J2: what a clearance is measured on: a SubD's smooth surface as a fine mesh (its vertices on the limit surface;
// four times subdivided for a light net), kept while the SubD is the same; anything else as it is.
int limitLevels(const ON_SubD& s) { return s.FaceCount() > 4000 ? 2 : s.FaceCount() > 1000 ? 3 : 4; }
std::shared_ptr<const ON_Geometry> limitSurfaceOf(const std::shared_ptr<const ON_Geometry>& g)
{
    const auto* sd = ON_SubD::Cast(g.get());
    if (!sd) return g;
    static std::mutex lock;
    static std::vector<std::pair<std::weak_ptr<const ON_Geometry>, std::shared_ptr<const ON_Geometry>>> kept;
    std::lock_guard<std::mutex> hold(lock);
    for (const auto& [w, m] : kept)
        if (w.lock() == g) return m;
    auto m = std::make_shared<ON_Mesh>(subdSurfaceMesh(*sd, limitLevels(*sd)));
    if (kept.size() >= 4) kept.erase(kept.begin());
    kept.push_back({g, m});
    return m;
}
// About how far a chord of that mesh lies off the limit surface (its longest side squared over 8 times the box's
// half diagonal, as a circle that size bends).
double limitMeshSag(const std::shared_ptr<const ON_Geometry>& a, const std::shared_ptr<const ON_Geometry>& b)
{
    double sag = 0;
    for (const auto& g : {a, b}) {
        const auto* m = ON_Mesh::Cast(limitSurfaceOf(g).get());
        if (!m || !ON_SubD::Cast(g.get()) || m->FaceCount() == 0) continue;
        double side = 0;
        for (int i = 0; i < m->FaceCount(); i += std::max(1, m->FaceCount() / 2000)) {
            const ON_MeshFace& f = m->m_F[i];
            side = std::max(side, ON_3dPoint(m->Vertex(f.vi[0])).DistanceTo(m->Vertex(f.vi[2])));
        }
        const double r = std::max(m->BoundingBox().Diagonal().Length() / 4, 1e-12);
        sag = std::max(sag, side * side / (8 * r));
    }
    return sag;
}

// Card CODEGEN2: clearance over many ids (curves among them, hidden or not, against a SubD's fine limit mesh) hung for
// minutes: each pair has at most kPairSeconds, the whole check kClearanceSeconds; pairs past it are listed as not
// measured, never waited for.
constexpr double kPairSeconds = 4, kClearanceSeconds = 20;

void clearanceNotMeasured(const Object& a, const Object& b, const CheckRequest& req, Out& out)
{
    Info r = Info::mapOf();
    r.set("check", Info::of("clearance"));
    r.set("ids", Info::listOf({Info::of(double(a.id)), Info::of(double(b.id))}));
    r.set("state", Info::of("not measured"));
    const std::string why = "not measured: the check's time limit (" + fmt(kClearanceSeconds) + " s for clearance) was reached; check fewer ids at a time";
    r.set("summary", Info::of(why));
    out.add(std::move(r), !req.clearance, "clearance, " + objName(a.id) + " and " + objName(b.id) + ": " + why);
}

void clearancePair(const Document& doc, const Object& a, const Object& b, const CheckRequest& req, double tol, double slack, Out& out, double seconds)
{
    Info r = Info::mapOf();
    r.set("check", Info::of("clearance"));
    r.set("ids", Info::listOf({Info::of(double(a.id)), Info::of(double(b.id))}));
    const auto ga = measurable(a), gb = measurable(b);
    ClosestPair cp;
    // Card 39J2: a SubD is measured on its smooth (limit) surface: a fine mesh of it, each vertex on the limit surface.
    const auto da = limitSurfaceOf(ga), db = limitSurfaceOf(gb);
    const bool gotDistance = closestBetween(*da, *db, tol, cp, seconds);
    if (gotDistance && cp.cut) r.set("cut", Info::of("the search stopped at its time limit (" + fmt(seconds) + " s): the nearest found by then"));
    // Passing into each other: the boolean intersection's volume for two closed polysurfaces; otherwise (or when it
    // fails) Clash on their display meshes.
    bool interfere = false, measuredVolume = false;
    double overlap = 0;
    const auto* ba = ON_Brep::Cast(ga.get());
    const auto* bb = ON_Brep::Cast(gb.get());
    if (ba && bb && ba->IsSolid() && bb->IsSolid()) {
        const BooleanResult br = booleanSolids(*ba, *bb, BooleanOp::Intersection, tol);
        if (br.error.empty()) {
            measuredVolume = true;
            for (const auto& x : br.breps) overlap += brepVolume(*x).value;
            const double small = 1e-9 * std::min(brepVolume(*ba).value, brepVolume(*bb).value);
            interfere = overlap > std::max(small, tol * tol * tol);
        }
    }
    std::string kind;
    if (!measuredVolume) {
        std::vector<ClashObject> objs(2);
        objs[0].mesh = cachedMesh(ga), objs[0].closed = closedOf(*ga);
        objs[1].mesh = cachedMesh(gb), objs[1].closed = closedOf(*gb);
        if (objs[0].mesh && objs[1].mesh) {
            for (const ClashResult& c : findClashes(objs, {0}, {1}, 0, tol)) {
                if (c.kind == ClashResult::Kind::Intersect || c.kind == ClashResult::Kind::Inside) interfere = true;
                if (c.kind == ClashResult::Kind::Inside) kind = "one inside the other";
            }
        }
    }
    const double distance = interfere ? 0.0 : (gotDistance ? cp.distance : std::numeric_limits<double>::quiet_NaN());
    const bool touching = !interfere && gotDistance && (cp.touching || cp.distance <= tol);
    const std::string state = interfere ? "intersect" : touching ? "touch" : "clear";
    r.set("state", Info::of(state));
    if (!kind.empty()) r.set("how", Info::of(kind));
    if (measuredVolume) r.set("overlap_volume", Info::of(overlap));
    if (gotDistance) {
        r.set("distance", Info::of(distance));
        if (ON_SubD::Cast(ga.get()) || ON_SubD::Cast(gb.get()))
            r.set("measured_on", Info::of("the SubD's smooth (limit) surface: a fine mesh of it, within about " + fmt(limitMeshSag(ga, gb)) + " of it"));
        if (!interfere) {
            r.set("point_a", Info::of(cp.a));
            r.set("point_b", Info::of(cp.b));
            // Batch 33C: between two edges (corners facing each other across a slanting gap) it is not a run of faces.
            if (cp.stretch) {
                ON_3dVector gap = cp.b - cp.a;
                gap.Unitize();
                // On an edge of a polysurface, and none of the flat faces at that edge faces along the gap.
                auto onEdge = [&](const ON_Geometry& g, const ON_3dPoint& p) {
                    const auto* b = ON_Brep::Cast(&g);
                    if (!b) return ON_Curve::Cast(&g) != nullptr;
                    const double near = std::max(10 * tol, 1e-6);
                    bool edge = false;
                    for (int i = 0; i < b->m_E.Count(); ++i) {
                        if (!b->m_E[i].BoundingBox().IsPointIn(p, false) &&
                            b->m_E[i].BoundingBox().MinimumDistanceTo(p) > near)
                            continue;
                        if (b->m_E[i].PointAt(closestParameter(b->m_E[i], p)).DistanceTo(p) > near) continue;
                        edge = true;
                        for (int k = 0; k < b->m_E[i].m_ti.Count(); ++k) {
                            const ON_BrepTrim& tr = b->m_T[b->m_E[i].m_ti[k]];
                            const ON_BrepFace* f = tr.Face();
                            ON_Plane pl;
                            if (f && f->IsPlanar(&pl, near) && std::fabs(pl.zaxis * gap) > 0.999) return false;
                        }
                    }
                    return edge;
                };
                const bool edges = gap.IsUnitVector() && onEdge(*ga, cp.a) && onEdge(*gb, cp.b);
                r.set("along", Info::of(edges ? "the same distance holds along a stretch of two parallel edges (not faces facing each other)"
                                              : "the same distance holds along a stretch of parallel faces facing each other"));
            }
        }
    } else {
        r.set("distance", Info::of("not measured (a kind ClosestPt cannot take)"));
    }
    bool pass = !interfere;
    std::string why;
    if (interfere)
        why = "they intersect" + (measuredVolume ? " (overlap volume " + fmt(overlap) + ")" : kind.empty() ? "" : " (" + kind + ")");
    if (req.clearance) {
        r.set("required", Info::of(*req.clearance));
        if (pass && gotDistance && distance < *req.clearance - slack) {
            pass = false;
            why = fmt(distance) + " apart, less than the " + fmt(*req.clearance) + " required (nearest at " + fmt(cp.a) + " and " + fmt(cp.b) + ")";
        } else if (pass && !gotDistance) {
            pass = false;
            why = "the distance could not be measured";
        }
    }
    std::string summary = interfere ? why : touching ? "they touch (0 apart)" : gotDistance ? fmt(distance) + " apart" : "no overlap";
    if (req.clearance && pass) summary += ", at least " + fmt(*req.clearance) + " as required";
    r.set("summary", Info::of(summary));
    (void)doc;
    out.add(std::move(r), pass, "clearance, " + objName(a.id) + " and " + objName(b.id) + ": " + (why.empty() ? summary : why));
}

// ---- Self-intersections of meshes ---------------------------------------------------------------------------------

// Whether segment p0-p1 crosses the inside of triangle t (not at its ends nor at the triangle's edges).
bool segmentCrosses(const ON_3dPoint& p0, const ON_3dPoint& p1, const Tri& t, double eps, ON_3dPoint* where)
{
    ON_3dVector n = ON_CrossProduct(t.b - t.a, t.c - t.a);
    if (!n.Unitize()) return false;
    const double d0 = n * (p0 - t.a), d1 = n * (p1 - t.a);
    if (std::abs(d0) <= eps || std::abs(d1) <= eps || (d0 > 0) == (d1 > 0)) return false;
    const double s = d0 / (d0 - d1);
    const ON_3dPoint q = p0 + s * (p1 - p0);
    // Inside every edge by more than eps.
    const ON_3dPoint c[3] = {t.a, t.b, t.c};
    for (int i = 0; i < 3; ++i) {
        ON_3dVector e = c[(i + 1) % 3] - c[i];
        ON_3dVector inward = ON_CrossProduct(n, e);
        if (!inward.Unitize()) return false;
        if (inward * (q - c[i]) <= eps) return false;
    }
    if (where) *where = q;
    return true;
}

}  // namespace

std::vector<ON_3dPoint> meshSelfIntersections(const ON_Mesh& m, double tol, size_t cap, bool* checked)
{
    std::vector<ON_3dPoint> hits;
    if (checked) *checked = true;
    std::vector<Tri> tris;
    for (int i = 0; i < m.FaceCount(); ++i) {
        const ON_MeshFace& f = m.m_F[i];
        tris.push_back({m.Vertex(f.vi[0]), m.Vertex(f.vi[1]), m.Vertex(f.vi[2])});
        if (f.IsQuad()) tris.push_back({m.Vertex(f.vi[0]), m.Vertex(f.vi[2]), m.Vertex(f.vi[3])});
    }
    if (tris.size() > 600000) {
        if (checked) *checked = false;
        return hits;
    }
    const double eps = std::max(1e-9, 1e-7 * m.BoundingBox().Diagonal().Length());
    std::vector<ON_BoundingBox> boxes(tris.size());
    std::vector<int> order(tris.size());
    for (size_t i = 0; i < tris.size(); ++i) {
        boxes[i].Set(tris[i].a, false), boxes[i].Set(tris[i].b, true), boxes[i].Set(tris[i].c, true);
        order[i] = int(i);
    }
    std::sort(order.begin(), order.end(), [&](int x, int y) { return boxes[size_t(x)].m_min.x < boxes[size_t(y)].m_min.x; });
    (void)tol;
    for (size_t i = 0; i < order.size() && hits.size() < cap; ++i) {
        const Tri& a = tris[size_t(order[i])];
        const ON_BoundingBox& ba = boxes[size_t(order[i])];
        for (size_t j = i + 1; j < order.size(); ++j) {
            const ON_BoundingBox& bb = boxes[size_t(order[j])];
            if (bb.m_min.x > ba.m_max.x + eps) break;
            if (bb.m_min.y > ba.m_max.y + eps || bb.m_max.y < ba.m_min.y - eps || bb.m_min.z > ba.m_max.z + eps || bb.m_max.z < ba.m_min.z - eps)
                continue;
            const Tri& b = tris[size_t(order[j])];
            ON_3dPoint q;
            const bool cross = segmentCrosses(a.a, a.b, b, eps, &q) || segmentCrosses(a.b, a.c, b, eps, &q) || segmentCrosses(a.c, a.a, b, eps, &q) ||
                               segmentCrosses(b.a, b.b, a, eps, &q) || segmentCrosses(b.b, b.c, a, eps, &q) || segmentCrosses(b.c, b.a, a, eps, &q);
            if (cross) {
                hits.push_back(q);
                if (hits.size() >= cap) break;
            }
        }
    }
    return hits;
}

WallResult thinnestWall(const std::shared_ptr<const ON_Geometry>& given, double thinBelow)
{
    WallResult w;
    if (!given) {
        w.why = "no geometry";
        return w;
    }
    std::shared_ptr<const ON_Geometry> g = given;
    // Batch 33C: a SubD's walls are measured on its smooth surface (as Mesh makes it), kept while the SubD is the same.
    if (const auto* sd = ON_SubD::Cast(given.get())) {
        if (!sd->IsSolid()) {
            w.why = "not closed: a wall needs an inside";
            return w;
        }
        static std::mutex lock;
        static std::weak_ptr<const ON_Geometry> lastSubD;
        static std::shared_ptr<const ON_Geometry> lastMesh;
        std::lock_guard<std::mutex> hold(lock);
        if (lastSubD.lock() != given || !lastMesh) {
            auto mesh = std::make_shared<ON_Mesh>(subdSurfaceMesh(*sd, sd->FaceCount() > 4000 ? 1 : 2));
            // Facing out (the rays go in along the normals): turned when its faces face in (a negative volume).
            double vol = 0;
            for (int i = 0; i < mesh->FaceCount(); ++i) {
                const ON_MeshFace& f = mesh->m_F[i];
                auto tet = [&](int a, int b, int c) {
                    vol += ON_3dVector(mesh->Vertex(a)) * ON_CrossProduct(ON_3dVector(mesh->Vertex(b)), ON_3dVector(mesh->Vertex(c)));
                };
                tet(f.vi[0], f.vi[1], f.vi[2]);
                if (f.IsQuad()) tet(f.vi[0], f.vi[2], f.vi[3]);
            }
            if (vol < 0) mesh->Flip();
            lastMesh = mesh;
            lastSubD = given;
        }
        g = lastMesh;
    }
    if (!(ON_Brep::Cast(g.get()) || ON_Mesh::Cast(g.get()))) {
        w.why = "walls are measured on closed polysurfaces and meshes";
        return w;
    }
    if (!closedOf(*g)) {
        w.why = "not closed: a wall needs an inside";
        return w;
    }
    const auto t = cachedThicknessMesh(g);
    if (!t || !t->mesh) {
        w.why = "it could not be meshed";
        return w;
    }
    const DisplayMesh& m = *t->mesh;
    double total = 0, thin = 0, weighted = 0;
    bool any = false;
    for (size_t i = 0; i < t->thickness.size(); ++i) {
        const double v = t->thickness[i];
        if (!std::isfinite(v)) continue;
        ++w.samples;
        total += t->area[i];
        weighted += v * t->area[i];
        w.thickest = std::max(w.thickest, v);
        if (v < thinBelow) thin += t->area[i];
        if (!any || v < w.thinnest) {
            any = true;
            w.thinnest = v;
            w.at = m.vertices[i];
            w.across = m.vertices[i] - v * m.normals[i];
        }
    }
    if (!any) {
        w.why = "no ray met the far side";
        return w;
    }
    w.measured = true;
    w.thinShare = total > 0 ? thin / total : 0;
    w.mean = total > 0 ? weighted / total : w.thinnest;
    w.spacing = std::max(g->BoundingBox().Diagonal().Length(), 1e-9) / 60;
    w.meshDeviation = ON_Mesh::Cast(g.get()) ? 0.0 : displaySettings(*g).maxDeviation;
    return w;
}

const std::vector<std::string>& checkNames()
{
    static const std::vector<std::string> n = {"valid", "closed", "volume", "area", "box", "clearance", "wall", "expect", "printable", "symmetry", "capacity", "openings",
                                                  // batch 34A: surface quality
                                                  "continuity", "curvature", "fairness", "reflection", "draft", "deviation",
                                                  "volume_diff",  // card SCULPT-AI-D
                                                  "building",  // card 35C
                                                  "curved",    // card 59E-2
                                                  "style_fit",  // card 61A
                                                  "jewelry_ready",  // card 66E
                                                  "vehicle_package",  // card 67A
                                                  "vehicle_surface",  // card 67B
                                                  "vehicle_anatomy",  // card 67F
                                                  "mesh_health",  // card 54C
                                                  "base_surface",  // card BASE-B
                                                  "likeness"};  // card LIKE
    return n;
}

Info compareExpect(const Info& d, const Expect& e, double defaultTol)
{
    Info r = Info::mapOf();
    Info items = Info::listOf({});
    bool all = true;
    const double tol = e.tol.value_or(defaultTol);
    const double rel = e.relTol.value_or(0.001);
    auto item = [&](const char* field, Info want, Info got, bool pass) {
        Info i = Info::mapOf();
        i.set("field", Info::of(field));
        i.set("want", std::move(want));
        i.set("got", std::move(got));
        i.set("pass", Info::of(pass));
        items.list.push_back(std::move(i));
        all = all && pass;
    };
    auto number = [&](const Info* v, std::optional<double>& out) {
        if (v && v->kind == Info::Kind::Number) out = v->number;
    };
    auto vec = [&](const Info* v) -> std::optional<ON_3dPoint> {
        if (!v || v->kind != Info::Kind::List || v->list.size() != 3) return std::nullopt;
        return ON_3dPoint(v->list[0].number, v->list[1].number, v->list[2].number);
    };
    const Info* box = d.get("box");
    auto boxPart = [&](const char* k) { return box ? vec(box->get(k)) : std::nullopt; };
    auto length3 = [&](const char* field, const ON_3dPoint& want, std::optional<ON_3dPoint> got) {
        bool pass = bool(got);
        if (got)
            for (int i = 0; i < 3; ++i) pass = pass && std::abs((*got)[i] - want[i]) <= tol;
        item(field, Info::of(want), got ? Info::of(*got) : Info::of("none"), pass);
    };
    if (e.kind) {
        const Info* k = d.get("kind");
        const std::string got = k ? k->text : std::string();
        item("kind", Info::of(*e.kind), Info::of(got), lower(got) == lower(*e.kind));
    }
    auto flag = [&](const char* field, const std::optional<bool>& want) {
        if (!want) return;
        const Info* v = d.get(field);
        if (!v || v->kind != Info::Kind::Bool) return item(field, Info::of(*want), Info::of("none"), false);
        item(field, Info::of(*want), Info::of(v->flag), v->flag == *want);
    };
    flag("closed", e.closed);
    flag("valid", e.valid);
    if (e.size) length3("size", ON_3dPoint(*e.size), boxPart("size"));
    if (e.min) length3("min", *e.min, boxPart("min"));
    if (e.max) length3("max", *e.max, boxPart("max"));
    if (e.centre) length3("centre", *e.centre, vec(d.get("centre")));
    auto measure = [&](const char* field, const std::optional<double>& want, bool relative, const char* missing) {
        if (!want) return;
        std::optional<double> got;
        number(d.get(field), got);
        if (!got) return item(field, Info::of(*want), Info::of(missing), false);
        const double allowed = relative ? std::max(rel * std::abs(*want), 1e-12) : tol;
        item(field, Info::of(*want), Info::of(*got), std::abs(*got - *want) <= allowed);
    };
    measure("volume", e.volume, true, "none (not closed)");
    measure("area", e.area, true, "none");
    measure("length", e.length, false, "none (not a curve)");
    measure("radius", e.radius, false, "none (not an arc or circle)");
    auto count = [&](const char* field, const std::optional<int>& want) {
        if (!want) return;
        std::optional<double> got;
        number(d.get(field), got);
        item(field, Info::of(*want), got ? Info::of(int(*got)) : Info::of("none"), got && int(*got) == *want);
    };
    count("faces", e.faces);
    count("edges", e.edges);
    r.set("pass", Info::of(all));
    r.set("tol", Info::of(tol));
    if (e.volume || e.area) r.set("rel_tol", Info::of(rel));
    r.set("items", std::move(items));
    if (!e.ignored.empty()) {
        Info ig = Info::listOf({});
        for (const auto& s : e.ignored) ig.list.push_back(Info::of(s));
        r.set("ignored", std::move(ig));
    }
    return r;
}

Info runChecks(const Document& doc, const CheckRequest& req)
{
    Info answer = Info::mapOf();
    auto error = [&](const std::string& why) {
        Info e = Info::mapOf();
        e.set("error", Info::of(why));
        return e;
    };
    const double absTol = std::max(doc.absoluteTolerance(), 1e-9);
    const double slack = req.tol.value_or(10 * absTol);

    // Which checks.
    std::set<std::string> want;
    for (const auto& c : req.checks) {
        const std::string k = lower(c);
        if (std::find(checkNames().begin(), checkNames().end(), k) == checkNames().end()) {
            std::string all;
            for (const auto& n : checkNames()) all += (all.empty() ? "" : ", ") + n;
            return error("No check '" + c + "'. The checks: " + all + ".");
        }
        want.insert(k);
    }
    if (want.empty() && req.samplePoints > 0) want = {"sample"};  // card 35L-D: only the points
    if (want.empty()) {
        want = {"valid", "closed", "volume", "area", "box"};
        if (!req.ids.empty()) want.insert("openings");  // card 39J2: given objects get their openings counted
        if (!req.referencePoints.empty()) want = {"deviation"};  // card 35L-D
        if (!req.against.empty() || req.clearance) want.insert("clearance");
        if (req.minWall) want.insert("wall");
        if (!req.expect.empty()) want.insert("expect");
        if (req.symmetry) want.insert("symmetry");
        // Batch 34A: the surface-quality requirements ask for their checks.
        if (req.level) want.insert("continuity");
        if (req.minRadius) want.insert("curvature");
        if (req.maxInflections || req.maxInflectionsTotal) want.insert("fairness");
        if (req.minDraft) want.insert("draft");
        if (req.maxDeviation) want.insert("deviation");
        if (req.building) want.insert("building");  // card 35C
        if (req.curved) want.insert("curved");      // card 59E-2
        if (req.baseSurface) want.insert("base_surface");  // card BASE-B
        if (req.likeness) want.insert("likeness");          // card LIKE
        if (req.style) want.insert("style_fit");    // card 61A
        if (!req.process.empty()) want.insert("jewelry_ready");  // card 66E
    }
    if (want.count("expect") && req.expect.empty()) return error("expect: give the requirements (expect={\"size\": [40, 20, 6], ...} or a list of them).");

    // Which objects.
    std::vector<const Object*> objs;
    auto take = [&](ObjectId id, std::vector<const Object*>& into) -> bool {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) return false;
        into.push_back(o);
        return true;
    };
    for (ObjectId id : req.ids)
        if (!take(id, objs)) return error("No object with id " + std::to_string(id) + " (get_scene lists them).");
    if (req.ids.empty())
        for (const Object& o : doc.objects())
            if (o.geometry && !o.hidden && !o.reference && doc.layerShown(o.layer) && (isSolidKind(*o.geometry) || ON_Curve::Cast(o.geometry.get())))
                objs.push_back(&o);
    std::vector<const Object*> others;
    for (ObjectId id : req.against)
        if (!take(id, others)) return error("No object with id " + std::to_string(id) + " in against (get_scene lists them).");
    if (objs.empty() && !want.count("building") && !want.count("curved")) return error("Nothing to check: give ids, or put objects in the model.");

    const std::set<std::string>& runChecksWant = want;
    Out out;
    // Batch 32A: with no checks named, each object gets the ones that fit it: a curve is not judged closed or for a
    // volume or area (a rail's path is meant to be open); checking the whole model, an open surface or polysurface is
    // not judged closed or for a volume either. Each one left out is said in "not_checked".
    const bool fitted = req.checks.empty();
    Info notChecked = Info::listOf({});
    // ---- Per object: valid, closed, volume, area, box.
    const bool perObject = runChecksWant.count("valid") || runChecksWant.count("closed") || runChecksWant.count("volume") ||
                           runChecksWant.count("area") || runChecksWant.count("box");
    for (const Object* o : objs) {
        if (!perObject) break;  // batch 34A: none of them asked for (get_object's details take long on a big polysurface)
        const Info details = objectDetails(doc, *o);
        const ON_Geometry& g = *o->geometry;
        std::set<std::string> here = runChecksWant;
        if (fitted && ON_Curve::Cast(&g)) {
            here.erase("closed"), here.erase("volume"), here.erase("area");
            notChecked.list.push_back(Info::of(objName(o->id) + " (a curve): closed, volume and area are not checked on curves"));
        } else if (fitted && req.ids.empty() && isSolidKind(g) && !closedOf(*measurable(*o))) {
            here.erase("closed"), here.erase("volume");
            notChecked.list.push_back(Info::of(objName(o->id) + " (an open " + objectKindName(g) +
                                               "): closed and volume are not checked on open surfaces when checking the whole model "
                                               "(give its id, or checks=[\"closed\"], to check it as a solid)"));
        }
        if (here.count("valid")) {
            const CheckResult c = checkGeometry(g, absTol);
            Info r = row("valid", o->id);
            r.set("summary", Info::of(c.summary));
            if (!c.valid) {
                Info where = Info::listOf({});
                for (const auto& s : c.details) where.list.push_back(Info::of(s));
                r.set("where", std::move(where));
            }
            if (c.inward) r.set("inward", Info::of(true)), r.set("signed_volume", Info::of(c.volume));  // card 35L-B: reported, not changed
            out.add(std::move(r), c.valid && !c.inward, "valid, " + objName(o->id) + ": " + c.summary);
        }
        if (here.count("closed")) {
            Info r = row("closed", o->id);
            const Info* c = details.get("closed");
            const bool closed = c && c->kind == Info::Kind::Bool && c->flag;
            r.set("closed", Info::of(closed));
            ON_3dPoint where = ON_3dPoint::UnsetPoint;
            const int open = openEdges(*measurable(*o), &where);
            std::string why = closed ? "closed" : c ? "open" : "not a kind that closes (a point, text ...)";
            if (open) {
                r.set("open_edges", Info::of(open));
                r.set("open_edge_at", Info::of(where));
                why = "open: " + std::to_string(open) + (open == 1 ? " open edge" : " open edges") + ", one at " + fmt(where);
            }
            r.set("summary", Info::of(why));
            out.add(std::move(r), closed, "closed, " + objName(o->id) + ": " + why);
        }
        auto value = [&](const char* check, const char* key, const char* missing) {
            if (!here.count(check)) return;
            Info r = row(check, o->id);
            const Info* v = details.get(key);
            if (v) r.set(key, *v);
            if (std::string(check) == "volume")
                if (const Info* c = details.get("volume_centroid")) r.set("centroid", *c);
            if (!v) r.set("summary", Info::of(missing));
            out.add(std::move(r), v != nullptr, std::string(check) + ", " + objName(o->id) + ": " + missing);
        };
        value("volume", "volume", "no volume: not closed (or not a solid kind)");
        value("area", "area", "no area: not a surface, polysurface or mesh");
        value("box", "box", "no box");
    }

    // ---- Card 39J2: openings (open rims and recess mouths), counted on SubDs, meshes and polysurfaces.
    if (want.count("openings"))
        for (const Object* o : objs) {
            const ON_Geometry& g = *o->geometry;
            const bool kind = ON_SubD::Cast(&g) || (ON_Mesh::Cast(&g) && !isSdf(g)) || ON_Brep::Cast(&g) || ON_Extrusion::Cast(&g);
            if (!kind) continue;
            const OpeningsReport rep = openingsOf(o->geometry);
            Info r = row("openings", o->id);
            const Info i = openingsInfo(rep);
            for (const auto& [k, v] : i.map) r.set(k, v);
            out.add(std::move(r), rep.measured, "openings, " + objName(o->id) + ": " + rep.text());
        }

    // ---- Clearance and interference.
    if (want.count("clearance")) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(int(kClearanceSeconds));
        auto pair = [&](const Object& a, const Object& b) {
            const double left = std::chrono::duration<double>(until - std::chrono::steady_clock::now()).count();
            if (left <= 0.05) return clearanceNotMeasured(a, b, req, out);
            clearancePair(doc, a, b, req, absTol, slack, out, std::min(kPairSeconds, left));
        };
        if (!others.empty()) {
            for (const Object* a : objs)
                for (const Object* b : others)
                    if (a != b) pair(*a, *b);
        } else if (objs.size() >= 2) {
            for (size_t i = 0; i < objs.size(); ++i)
                for (size_t j = i + 1; j < objs.size(); ++j) pair(*objs[i], *objs[j]);
        } else {
            return error("clearance: give against (the other group's ids), or two or more ids.");
        }
    }

    // ---- Walls.
    auto wallRow = [&](const char* check, const Object& o, Info& r) -> std::pair<bool, std::string> {
        const WallResult w = thinnestWall(measurable(o), req.minWall.value_or(0));
        if (!w.measured) {
            r.set("summary", Info::of("not measured: " + w.why));
            return {false, "not measured: " + w.why};
        }
        r.set("thinnest", Info::of(w.thinnest));
        r.set("thickest", Info::of(w.thickest));  // card 34C: min and max (an even wall: close together)
        r.set("mean", Info::of(w.mean));
        r.set("at", Info::of(w.at));
        r.set("across_to", Info::of(w.across));
        r.set("samples", Info::of(int(w.samples)));
        r.set("spacing_at_most", Info::of(w.spacing));
        r.set("accuracy",
              Info::of("measured along the surface normal at " + std::to_string(w.samples) + " points no more than " + fmt(w.spacing) +
                       " apart; each value within about " + fmt(std::max(w.meshDeviation, absTol)) +
                       " (the mesh's distance from the surface); a thin spot narrower than the spacing can be missed"));
        std::string summary = "thinnest wall " + fmt(w.thinnest) + " at " + fmt(w.at) + "; thickest " + fmt(w.thickest) + ", mean " + fmt(w.mean);
        bool pass = true;
        if (req.minWall) {
            r.set("required", Info::of(*req.minWall));
            r.set("thinner_share", Info::of(w.thinShare));
            pass = w.thinnest >= *req.minWall - std::max(slack, w.meshDeviation);
            summary += pass ? ", at least " + fmt(*req.minWall) + " as required"
                            : ", thinner than the " + fmt(*req.minWall) + " required over " + fmt(100 * w.thinShare) + " % of the surface";
        }
        (void)check;
        r.set("summary", Info::of(summary));
        return {pass, summary};
    };
    if (want.count("wall"))
        for (const Object* o : objs) {
            Info r = row("wall", o->id);
            const auto [pass, line] = wallRow("wall", *o, r);
            out.add(std::move(r), pass, "wall, " + objName(o->id) + ": " + line);
        }

    // ---- Batch 33C: what a container holds, standing upright (+Z up), filled until it spills.
    if (want.count("capacity"))
        for (const Object* o : objs) {
            Info r = row("capacity", o->id);
            const CapacityResult c = capacityOf(*measurable(*o), absTol);
            if (!c.measured) {
                r.set("summary", Info::of("not measured: " + c.why));
                out.add(std::move(r), false, "capacity, " + objName(o->id) + ": not measured: " + c.why);
                continue;
            }
            r.set("capacity", Info::of(c.volume));
            const bool mm = doc.units() == ON::LengthUnitSystem::Millimeters;
            if (mm) r.set("millilitres", Info::of(c.volume / 1000));
            if (c.volume > 0) {
                r.set("fill_level", Info::of(c.level));
                r.set("deepest_at", Info::of(c.at));
            }
            r.set("accuracy", Info::of("about " + fmt(c.cell) + " across (a grid of columns); upright, +Z up, filled until it spills"));
            const std::string line = c.volume > 0 ? "holds " + fmt(c.volume) + (mm ? " (" + fmt(c.volume / 1000) + " ml)" : "") +
                                                        ", filled to z " + fmt(c.level)
                                                  : "holds nothing standing upright (no hollow open upward)";
            r.set("summary", Info::of(line));
            out.add(std::move(r), c.volume > 0, "capacity, " + objName(o->id) + ": " + line);
        }

    // ---- Dimension requirements.
    if (want.count("expect")) {
        for (const Expect& e : req.expect) {
            std::vector<const Object*> targets;
            if (e.id) {
                if (!take(*e.id, targets)) return error("expect: no object with id " + std::to_string(*e.id) + ".");
            } else {
                targets = objs;
            }
            for (const Object* o : targets) {
                Info r = row("expect", o->id);
                const Info c = compareExpect(objectDetails(doc, *o), e, slack);
                bool pass = c.get("pass")->flag;
                std::string bad;
                for (const auto& kv : c.map) r.set(kv.first, kv.second);
                for (const Info& i : c.get("items")->list)
                    if (!i.get("pass")->flag) {
                        const Info* got = i.get("got");
                        const Info* wantV = i.get("want");
                        bad += (bad.empty() ? "" : "; ") + i.get("field")->text + " is " + got->json() + ", wanted " + wantV->json();
                    }
                r.set("summary", Info::of(pass ? "as expected" : bad));
                out.add(std::move(r), pass, "expect, " + objName(o->id) + ": " + bad);
            }
        }
    }

    // ---- Printable.
    if (want.count("printable"))
        for (const Object* o : objs) {
            Info r = row("printable", o->id);
            const auto g = measurable(*o);
            Info items = Info::listOf({});
            std::vector<std::string> bad;
            auto item = [&](const char* test, bool pass, const std::string& note, bool counts = true) {
                Info i = Info::mapOf();
                i.set("test", Info::of(test));
                i.set("pass", Info::of(pass));
                i.set("note", Info::of(note));
                items.list.push_back(std::move(i));
                if (counts && !pass) bad.push_back(note);
            };
            const bool closed = closedOf(*g);
            ON_3dPoint where = ON_3dPoint::UnsetPoint;
            const int open = openEdges(*g, &where);
            if (!(ON_Brep::Cast(g.get()) || ON_Mesh::Cast(g.get()) || ON_SubD::Cast(g.get()))) {
                item("closed", false, "not a solid: a curve, point or annotation cannot be printed");
            } else {
                item("closed", closed,
                     closed ? "closed" : open ? "not closed: " + std::to_string(open) + (open == 1 ? " open edge" : " open edges") + ", one at " + fmt(where) + " (Cap, or join the open edges)"
                                       : "not closed");
                // Normals: an oriented manifold, facing out.
                if (const auto* b = ON_Brep::Cast(g.get())) {
                    bool oriented = false, boundary = false;
                    const bool manifold = b->IsManifold(&oriented, &boundary);
                    // Facing out: a few points of its display mesh (normals as the faces face) stepped along their
                    // normals land outside; most of them, so one by a thin wall cannot decide it.
                    bool outward = true;
                    if (closed)
                        if (const auto dm = cachedMesh(g); dm && !dm->vertices.empty()) {
                            const double step = std::max(1e-4 * b->BoundingBox().Diagonal().Length(), 10 * absTol);
                            int out = 0, in = 0;
                            const size_t n = dm->vertices.size(), every = std::max<size_t>(1, n / 7);
                            for (size_t i = every / 2; i < n; i += every)
                                (insideSolid(*b, dm->vertices[i] + step * dm->normals[i]) ? in : out)++;
                            outward = out >= in;
                        }
                    const bool ok = manifold && oriented && outward;
                    item("normals", ok, !manifold ? "not manifold: an edge has more than two faces" : !oriented ? "faces turned different ways (Dir, UnifyMeshNormals)"
                                        : !outward ? "normals point in (Flip)" : "consistent, facing out");
                } else if (const auto* m = ON_Mesh::Cast(g.get())) {
                    // Batch 33C: the same judgement as MeshRepair and ExtractMeshEdges Type=NonManifold (the mesh's
                    // topology: corners at one place are one), so the three agree; degenerate faces are said apart.
                    const MeshRepairReport rep = meshRepairReport(*m);
                    const bool manifold = rep.nonManifoldEdges == 0, oriented = rep.normalsAgree;
                    double signedVolume = 0;
                    for (int i = 0; i < m->FaceCount(); ++i) {
                        const ON_MeshFace& f = m->m_F[i];
                        auto tet = [&](int a, int b2, int c) {
                            signedVolume += ON_3dVector(m->Vertex(a)) * ON_CrossProduct(ON_3dVector(m->Vertex(b2)), ON_3dVector(m->Vertex(c))) / 6;
                        };
                        tet(f.vi[0], f.vi[1], f.vi[2]);
                        if (f.IsQuad()) tet(f.vi[0], f.vi[2], f.vi[3]);
                    }
                    const bool outward = !closed || signedVolume > 0;
                    const bool ok = manifold && oriented && outward;
                    item("normals", ok, !manifold ? "not manifold: " + std::to_string(rep.nonManifoldEdges) +
                                                         (rep.nonManifoldEdges == 1 ? " edge has" : " edges have") +
                                                         " more than two faces (ExtractMeshEdges Type=NonManifold shows where; "
                                                         "ShrinkWrap makes a closed manifold mesh round it)"
                                        : !oriented ? "faces turned different ways (UnifyMeshNormals)"
                                        : !outward ? "normals point in (Flip)" : "consistent, facing out");
                    if (rep.degenerateFaces) {
                        // 2026-12-30 (a user's report): which faces, and what counts as no area.
                        std::string which;
                        const size_t shown = std::min<size_t>(rep.degenerateList.size(), 12);
                        for (size_t i = 0; i < shown; ++i) which += (i ? ", " : "") + std::to_string(rep.degenerateList[i]);
                        if (rep.degenerateFaces > int(shown)) which += " ...";
                        item("degenerate_faces", false,
                             std::to_string(rep.degenerateFaces) + (rep.degenerateFaces == 1 ? " face has" : " faces have") + " no area: face " +
                                 which + " (counted from 0), the first at " + fmt(rep.firstDegenerate) +
                                 "; no area: a corner twice, or a height across the longest side of at most " + fmt(rep.degenerateHeight) +
                                 " (CullDegenerateMeshFaces)");
                        Info faces = Info::listOf({});
                        for (int f : rep.degenerateList) faces.list.push_back(Info::of(double(f)));
                        r.set("degenerate_face_ids", std::move(faces));
                        r.set("degenerate_height", Info::of(rep.degenerateHeight));
                    }
                } else {
                    item("normals", closed, closed ? "a closed SubD: consistent" : "not checked: the SubD is open");
                }
                // Self-intersection.
                if (const auto* b = ON_Brep::Cast(g.get())) {
                    const auto curves = brepSelfIntersections(*b, absTol);
                    item("self_intersection", curves.empty(),
                         curves.empty() ? "none found" : std::to_string(curves.size()) + " place(s) where it passes through itself, one at " + fmt(curves[0]->PointAtStart()));
                } else if (const auto* m = ON_Mesh::Cast(g.get())) {
                    bool checked = true;
                    const auto hits = meshSelfIntersections(*m, absTol, 20, &checked);
                    if (!checked) item("self_intersection", true, "not checked: over 300 000 faces", false);
                    else
                        item("self_intersection", hits.empty(),
                             hits.empty() ? "none found" : "faces pass through each other, e.g. at " + fmt(hits[0]) + (hits.size() >= 20 ? " (20 or more places)" : ""));
                } else {
                    item("self_intersection", true, "not checked on a SubD (Mesh a copy to check it)", false);
                }
                // Walls.
                if (req.minWall) {
                    Info w = Info::mapOf();
                    const auto [pass, line] = wallRow("printable", *o, w);
                    item("min_wall", pass, line);
                } else {
                    item("min_wall", true, "not checked: give min_wall (the printer's thinnest wall)", false);
                }
            }
            r.set("items", std::move(items));
            std::string summary = bad.empty() ? "printable" : "not printable: ";
            for (size_t i = 0; i < bad.size(); ++i) summary += (i ? "; " : "") + bad[i];
            r.set("summary", Info::of(summary));
            out.add(std::move(r), bad.empty(), "printable, " + objName(o->id) + ": " + summary);
        }

    // ---- Symmetry (the objects together).
    if (want.count("symmetry")) {
        Info r = Info::mapOf();
        r.set("check", Info::of("symmetry"));
        Info idsInfo = Info::listOf({});
        ON_BoundingBox all;
        std::vector<std::shared_ptr<const ON_Geometry>> gs;
        for (const Object* o : objs) {
            idsInfo.list.push_back(Info::of(double(o->id)));
            const auto g = measurable(*o);
            if (ON_Curve::Cast(g.get()) || isSolidKind(*g)) gs.push_back(g);
            all.Union(objectBox(doc, *o));
        }
        r.set("ids", std::move(idsInfo));
        SymmetryPlane sp = req.symmetry.value_or(SymmetryPlane{});
        ON_3dPoint origin = sp.origin.value_or(all.IsValid() ? all.Center() : ON_3dPoint::Origin);
        ON_3dVector normal = ON_3dVector::XAxis;
        const std::string axis = lower(sp.axis);
        if (sp.normal) normal = *sp.normal;
        else if (axis == "y" || axis == "zx" || axis == "xz") normal = ON_3dVector::YAxis;
        else if (axis == "z" || axis == "xy" || axis == "yx") normal = ON_3dVector::ZAxis;
        if (!normal.Unitize()) return error("symmetry: the plane's normal is zero.");
        // Card CAGE2: no plane given: the one the objects are symmetric about is looked for (core/MirrorPlane.h): along the
        // world axes and the objects' own, through their middle (a car moved off the origin, or turned, is found).
        const bool search = sp.axis.empty() && !sp.normal && !sp.origin;
        // Points spread over the objects, mirrored, measured to the objects' meshes (curves: to their own points, densely).
        double deviation = 0;
        std::vector<Tri> tris = trianglesOf(gs, &deviation);
        std::vector<ON_3dPoint> samples;
        for (const auto& g : gs) {
            auto pts = spreadPoints(*g, 2500);
            samples.insert(samples.end(), pts.begin(), pts.end());
            if (ON_Curve::Cast(g.get())) {
                // A curve: its own dense points as tiny triangles (degenerate: the nearest point is the nearest sample).
                for (const auto& p : spreadPoints(*g, 20000)) tris.push_back({p, p, p});
                deviation = std::max(deviation, g->BoundingBox().Diagonal().Length() / 2000);
            }
            if (const auto m = cachedMesh(g))
                for (const auto& v : m->vertices) samples.push_back(v);
        }
        const TriGrid grid(std::move(tris));
        std::string found;
        if (search && !samples.empty()) {
            std::vector<ON_3dPoint> some;
            const size_t stride = std::max<size_t>(1, samples.size() / 4000);
            for (size_t i = 0; i < samples.size(); i += stride) some.push_back(samples[i]);
            const size_t quick = std::max<size_t>(1, samples.size() / 600);
            double bestMiss = 1e300;
            ON_3dPoint bo = origin;
            ON_3dVector bn = normal;
            for (const MirrorPlane& m : mirrorCandidates(some)) {
                double miss = 0;
                for (size_t i = 0; i < samples.size() && miss <= bestMiss; i += quick) {
                    const double d = grid.nearest(m.reflect(samples[i]), nullptr);
                    if (std::isfinite(d)) miss = std::max(miss, d);
                }
                if (miss < bestMiss - 1e-12) {
                    bestMiss = miss, bo = m.origin, bn = m.normal;
                    found = m.words();
                }
                if (bestMiss <= slack + deviation) break;  // the first that passes, in the order tried
            }
            origin = bo, normal = bn;
            r.set("plane", Info::of("found: " + found));
        }
        r.set("plane_origin", Info::of(origin));
        r.set("plane_normal", Info::of(normal));
        ON_Xform mirror;
        mirror.Mirror(origin, normal);
        double worst = 0;
        ON_3dPoint worstAt = ON_3dPoint::UnsetPoint, worstMirror = ON_3dPoint::UnsetPoint, worstNearest = ON_3dPoint::UnsetPoint;
        for (const auto& p : samples) {
            ON_3dPoint m = p;
            m.Transform(mirror);
            ON_3dPoint q;
            const double d = grid.nearest(m, &q);
            if (std::isfinite(d) && d > worst) worst = d, worstAt = p, worstMirror = m, worstNearest = q;
        }
        const bool pass = !samples.empty() && worst <= slack + deviation;
        r.set("deviation", Info::of(worst));
        if (worst > 0 && worstAt.IsValid()) {
            r.set("worst_at", Info::of(worstAt));
            r.set("mirrored_to", Info::of(worstMirror));
            r.set("nearest_there", Info::of(worstNearest));
        }
        r.set("tol", Info::of(slack));
        r.set("samples", Info::of(int(samples.size())));
        r.set("accuracy", Info::of("points of the objects mirrored and measured to their meshes, which lie within about " +
                                   fmt(std::max(deviation, absTol)) + " of the surfaces; passes when the deviation is within tol plus that"));
        const std::string about = found.empty() ? std::string() : " about " + found;
        const std::string summary = samples.empty() ? "nothing to measure"
                                    : pass ? "symmetric" + about + ": deviation " + fmt(worst)
                                           : "not symmetric: deviation " + fmt(worst) + " at " + fmt(worstAt) + " (its mirror " + fmt(worstMirror) +
                                                 " is that far from the objects)";
        r.set("summary", Info::of(summary));
        out.add(std::move(r), pass, "symmetry: " + summary);
    }

    // ---- Batch 34A (docs/commands/ai_freeform.md): surface quality (ModelCheckSurface.cpp).
    {
        std::vector<std::string> sq;
        for (const char* k : {"continuity", "reflection", "curvature", "fairness", "draft"})
            if (want.count(k)) sq.push_back(k);
        if (!sq.empty()) {
            std::string why;
            auto rows = surfaceQualityChecks(doc, req, objs, others, sq, why);
            if (!why.empty()) return error(why);
            for (auto& r : rows) out.add(std::move(r.row), r.pass, r.failLine);
        }
    }

    // ---- Batch 34A: how far apart two objects are (surface and surface, a point cloud or mesh and a surface, before and
    // after a rebuild): points spread over each measured to the other's mesh, the farthest made exact on the surface.
    // Card 35L-D (the eval's image tasks): points spread over the objects taken together, by area (an original model's
    // samples), and the deviation between the objects together and such points, both ways (control channel only).
    auto unionTriangles = [&](double* dev) {
        std::vector<std::shared_ptr<const ON_Geometry>> gs;
        for (const Object* o : objs)
            if (!ON_Curve::Cast(o->geometry.get())) gs.push_back(measurable(*o));
        return trianglesOf(gs, dev);
    };
    auto spreadOver = [](const std::vector<Tri>& tris, size_t n) {
        std::vector<double> acc;
        double total = 0;
        for (const Tri& t : tris) acc.push_back(total += ON_CrossProduct(t.b - t.a, t.c - t.a).Length() / 2);
        std::vector<ON_3dPoint> pts;
        if (tris.empty() || total <= 0) return pts;
        for (size_t k = 0; k < n; ++k) {
            const double at = (double(k) + 0.5) / double(n) * total;
            const size_t i = size_t(std::lower_bound(acc.begin(), acc.end(), at) - acc.begin());
            const Tri& t = tris[std::min(i, tris.size() - 1)];
            double u = std::fmod(0.5 + double(k) * 0.6180339887, 1.0), v = std::fmod(0.5 + double(k) * 0.7548776662, 1.0);
            if (u + v > 1) u = 1 - u, v = 1 - v;
            pts.push_back(t.a + u * (t.b - t.a) + v * (t.c - t.a));
        }
        return pts;
    };
    if (want.count("sample")) {
        const std::vector<Tri> tris = unionTriangles(nullptr);
        Info list = Info::listOf({});
        for (const ON_3dPoint& p : spreadOver(tris, size_t(std::clamp(req.samplePoints, 1, 20000)))) list.list.push_back(Info::of(p));
        Info r = Info::mapOf();
        r.set("check", Info::of("sample"));
        r.set("count", Info::of(int(list.list.size())));
        r.set("points", std::move(list));
        out.add(std::move(r), true, "");
    }
    if (want.count("deviation") && !req.referencePoints.empty()) {
        double dev = 0;
        std::vector<Tri> tris = unionTriangles(&dev);
        Info r = Info::mapOf();
        r.set("check", Info::of("deviation"));
        if (tris.empty()) {
            r.set("summary", Info::of("not measured: the objects have no surfaces"));
            out.add(std::move(r), false, "deviation: the objects have no surfaces");
        } else {
            const std::vector<ON_3dPoint> mine = spreadOver(tris, 4000);
            const TriGrid model(std::move(tris));
            std::vector<Tri> cloud;
            for (const ON_3dPoint& p : req.referencePoints) cloud.push_back({p, p, p});
            const TriGrid points(std::move(cloud));
            auto way = [](const std::vector<ON_3dPoint>& from, const TriGrid& to) {
                std::vector<double> d;
                for (const ON_3dPoint& p : from)
                    if (const double x = to.nearest(p, nullptr); std::isfinite(x)) d.push_back(x);
                std::sort(d.begin(), d.end());
                Info w = Info::mapOf();
                double sum = 0;
                for (double x : d) sum += x;
                w.set("max", Info::of(d.empty() ? 0.0 : d.back()));
                w.set("mean", Info::of(d.empty() ? 0.0 : sum / double(d.size())));
                w.set("p90", Info::of(d.empty() ? 0.0 : d[std::min(d.size() - 1, size_t(0.9 * double(d.size())))]));
                return w;
            };
            Info a = way(req.referencePoints, model), b = way(mine, points);
            const double mean = (a.get("mean")->number + b.get("mean")->number) / 2;
            const double worst = std::max(a.get("max")->number, b.get("max")->number);
            r.set("points_to_objects", a);
            r.set("objects_to_points", b);
            r.set("mean", Info::of(mean));
            r.set("max", Info::of(worst));
            r.set("p90", Info::of(std::max(a.get("p90")->number, b.get("p90")->number)));
            r.set("summary", Info::of("mean deviation " + fmt(mean) + ", max " + fmt(worst)));
            bool pass = !req.maxDeviation || worst <= *req.maxDeviation;
            out.add(std::move(r), pass, "deviation from the points: max " + fmt(worst));
        }
    }
    // Card SCULPT-AI-D: ids given with nothing to compare them with (no against, not a pair of ids), in a model that has
    // references: measured against the references, as way="both" does.
    bool againstReferences = false;
    if (want.count("deviation") && req.referencePoints.empty() && others.empty() && !req.together && !req.ids.empty() && objs.size() != 2) {
        bool allOurs = true;
        for (const Object* a : objs) allOurs = allOurs && !a->reference;
        if (allOurs)
            for (const Object& o : doc.objects()) againstReferences = againstReferences || (o.reference && o.geometry);
    }
    if (want.count("deviation") && req.referencePoints.empty() && (!req.fitWay.empty() || req.halfAxis >= 0 || !req.regions.empty() || againstReferences)) {
        // Card FIT-C (core/FitDeviation.h): deviation for fitting: one way or both, mean / p95 / max, per region, a half.
        FitDeviationRequest fr;
        for (const Object* a : objs)
            if (std::find(others.begin(), others.end(), a) == others.end()) fr.ours.push_back(a->id);
        for (const Object* b : others) fr.reference.push_back(b->id);
        std::string refSaid;
        if (fr.reference.empty()) {  // none given: the model's references
            for (const Object& o : doc.objects())
                if (o.reference && o.geometry && std::find(fr.ours.begin(), fr.ours.end(), o.id) == fr.ours.end()) fr.reference.push_back(o.id);
            refSaid = " (against: the model's references)";
        }
        if (fr.reference.empty()) return error("deviation: give against (the reference), or mark it with SetReference.");
        const std::string way = req.fitWay.empty() ? "both" : req.fitWay;
        if (way != "to" && way != "from" && way != "both") return error("deviation way is \"to\" (ids to against), \"from\" (against to ids) or \"both\".");
        fr.way = way;
        fr.halfAxis = req.halfAxis, fr.halfAt = req.halfAt, fr.halfSide = req.halfSide;
        for (const auto& g : req.regions) fr.regions.push_back({g.name, g.box, g.faces, g.ids});
        const FitDeviationResult fd = measureFitDeviation(doc, fr);
        if (!fd.why.empty()) return error("deviation: " + fd.why + ".");
        Info r = Info::mapOf();
        r.set("check", Info::of("deviation"));
        std::vector<Info> la, lb;
        for (ObjectId id : fr.ours) la.push_back(Info::of(double(id)));
        for (ObjectId id : fr.reference) lb.push_back(Info::of(double(id)));
        r.set("ids", Info::listOf(la));
        r.set("against", Info::listOf(lb));
        r.set("way", Info::of(way));
        if (!fd.half.empty()) r.set("half", Info::of(fd.half));
        auto statsInfo = [&](const FitStats& s) {
            Info m = Info::mapOf();
            if (!s.done) {
                m.set("measured", Info::of(false));
                return m;
            }
            m.set("mean", Info::of(s.mean));
            m.set("p95", Info::of(s.p95));
            m.set("max", Info::of(s.max));
            m.set("max_at", Info::of(s.maxAt));
            m.set("nearest_there", Info::of(s.nearest));
            m.set("samples", Info::of(s.n));
            // Card SCULPT-AI-D: the sides: where the ids have too much (they lie outside the reference) and too little.
            if (s.sided) {
                m.set("signed_mean", Info::of(s.signedMean));
                auto side = [&](double share, double mean, double max, const ON_3dPoint& at, const ON_3dPoint& there) {
                    Info x = Info::mapOf();
                    x.set("share", Info::of(share));
                    if (share > 0) {
                        x.set("mean", Info::of(mean));
                        x.set("max", Info::of(max));
                        x.set("max_at", Info::of(at));
                        x.set("nearest_there", Info::of(there));
                    }
                    return x;
                };
                m.set("too_much", side(s.moreShare, s.moreMean, s.moreMax, s.moreMaxAt, s.moreNearest));
                m.set("too_little", side(s.lessShare, s.lessMean, s.lessMax, s.lessMaxAt, s.lessNearest));
            }
            return m;
        };
        auto percent = [](double share) { return std::to_string(int(std::lround(100 * share))) + "%"; };
        auto line = [&](const FitStats& s) {
            if (!s.done) return std::string("nothing there");
            std::string t = "mean " + fmt(s.mean) + ", p95 " + fmt(s.p95) + ", max " + fmt(s.max) + " at " + fmt(s.maxAt);
            if (s.sided) {
                t += "; too much (the ids outside the reference) over " + percent(s.moreShare);
                if (s.moreShare > 0) t += ": mean " + fmt(s.moreMean) + ", max " + fmt(s.moreMax) + " at " + fmt(s.moreMaxAt);
                t += "; too little (inside it) over " + percent(s.lessShare);
                if (s.lessShare > 0) t += ": mean " + fmt(s.lessMean) + ", max " + fmt(s.lessMax) + " at " + fmt(s.lessMaxAt);
            }
            return t;
        };
        std::string summary;
        double worst = 0;
        // Regions sorted by their p95 (worst first) in the summary.
        std::vector<std::pair<double, std::string>> ranked;
        for (const char* w : {"to", "from"}) {
            const FitWay& fw = std::string(w) == "to" ? fd.to : fd.from;
            if (!fw.all.done) continue;
            Info m = statsInfo(fw.all);
            worst = std::max(worst, fw.all.max);
            const std::string label = std::string(w) == "to" ? "ids to against" : "against to ids";
            summary += (summary.empty() ? "" : "; ") + label + ": " + line(fw.all);
            if (!req.regions.empty()) {
                std::vector<Info> regs;
                for (size_t k = 0; k < req.regions.size() && k < fw.regions.size(); ++k) {
                    Info g = statsInfo(fw.regions[k]);
                    g.set("name", Info::of(req.regions[k].name));
                    regs.push_back(std::move(g));
                    if (fw.regions[k].done) ranked.push_back({fw.regions[k].p95, req.regions[k].name + " (" + w + ") p95 " + fmt(fw.regions[k].p95)});
                }
                m.set("regions", Info::listOf(regs));
            }
            if (!fw.sidesBy.empty())
                m.set("sides_by", Info::of(fw.sidesBy == "winding"
                                               ? std::string(w) == "to" ? "each point of the ids is outside the reference or inside it (a closed surface: its winding number)"
                                                                        : "each point of the reference is inside the ids or outside them (a closed surface: its winding number)"
                                               : std::string(w) == "to" ? "the reference is an open surface: the side its normals point to counts as outside"
                                                                        : "the ids are an open surface: the side their normals point to counts as outside"));
            r.set(std::string(w) == "to" ? "ids_to_against" : "against_to_ids", std::move(m));
        }
        std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (!ranked.empty()) {
            summary += "; worst regions: ";
            for (size_t k = 0; k < ranked.size() && k < 5; ++k) summary += (k ? ", " : "") + ranked[k].second;
        }
        r.set("max", Info::of(worst));
        r.set("reference_size", Info::of(fd.size));
        r.set("accuracy", Info::of("points spread by area over each side (a SubD on its smooth surface, subdivided, each point knowing its control "
                                   "face), about " + std::to_string(fr.samples) + " a side, measured to the other side's triangles; mean and p95 "
                                   "weighted by area" + std::string(fd.half.empty() ? "" : "; only points with " + fd.half + " (a half model)")));
        bool pass = true;
        if (req.maxDeviation) {
            r.set("required_max", Info::of(*req.maxDeviation));
            pass = worst <= *req.maxDeviation;
            summary += pass ? ", within " + fmt(*req.maxDeviation) : ", more than the " + fmt(*req.maxDeviation) + " allowed";
        }
        r.set("summary", Info::of(summary + refSaid));
        out.add(std::move(r), pass, "deviation (" + way + "): " + summary);
    } else
    if (want.count("deviation") && req.referencePoints.empty()) {
        std::vector<std::pair<const Object*, const Object*>> pairs;
        // Card 39Z: together: the ids as one shape against `against` as one (or, with no against, nothing to compare).
        std::vector<const Object*> groupA, groupB;
        if (req.together) {
            if (others.empty()) return error("deviation together: give against (the reference to compare the ids with, taken together).");
            for (const Object* a : objs)
                if (std::find(others.begin(), others.end(), a) == others.end()) groupA.push_back(a);
            groupB = others;
            if (groupA.empty()) return error("deviation together: the ids are all in against.");
        } else if (!others.empty()) {
            for (const Object* a : objs)
                for (const Object* b : others)
                    if (a != b) pairs.push_back({a, b});
        } else if (objs.size() == 2) {
            pairs.push_back({objs[0], objs[1]});
        } else {
            return error("deviation: give against (the object to compare with), or exactly two ids; ids alone are measured against the model's references "
                         "(SetReference marks one), and this model has none.");
        }
        struct Way {
            double max = 0, sum = 0;
            size_t n = 0;
            ON_3dPoint at = ON_3dPoint::UnsetPoint, there = ON_3dPoint::UnsetPoint;
            double accuracy = 0;
            bool done = false;
        };
        // From points spread over `from` to `to`: a grid of `to`'s triangles (a curve's or cloud's points as tiny ones).
        using Geoms = std::vector<std::shared_ptr<const ON_Geometry>>;
        auto measureMany = [&](const Geoms& fromList, const Geoms& toList) {
            Way w;
            std::vector<ON_3dPoint> pts;
            for (const auto& from : fromList)
                for (const ON_3dPoint& p : spreadPoints(*from, 4000)) pts.push_back(p);
            if (pts.empty() || toList.empty()) return w;
            const std::shared_ptr<const ON_Geometry>& to = toList.front();
            if (const auto field = toList.size() == 1 ? sdfOf(*to) : decltype(sdfOf(*to)){}) {  // card 37C: to an SDF object, measured with its field, not its mesh
                const SdfDeviation d = sdfDeviation(*field, pts);
                w.max = d.max, w.at = d.at, w.sum = d.mean * d.samples, w.n = size_t(d.samples), w.done = d.samples > 0;
                w.there = d.at, w.accuracy = absTol;
                return w;
            }
            double dev = 0;
            std::vector<Tri> tris;
            for (const auto& t : toList) {
                if (ON_Curve::Cast(t.get()) || ON_PointCloud::Cast(t.get())) {
                    for (const auto& p : spreadPoints(*t, 40000)) tris.push_back({p, p, p});
                    dev = std::max(dev, t->BoundingBox().Diagonal().Length() / 4000);
                } else {
                    double d = 0;
                    for (Tri& tr : trianglesOf({t}, &d)) tris.push_back(tr);
                    dev = std::max(dev, d);
                }
            }
            if (tris.empty()) return w;
            const TriGrid grid(std::move(tris));
            std::vector<std::pair<double, size_t>> far;
            for (size_t i = 0; i < pts.size(); ++i) {
                const double d = grid.nearest(pts[i], nullptr);
                if (!std::isfinite(d)) continue;
                far.push_back({d, i});
                w.sum += d, ++w.n;
            }
            if (!w.n) return w;
            // The farthest few measured exactly on a curve, surface or polysurface.
            std::sort(far.begin(), far.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
            bool exact = true;
            for (const auto& t : toList) exact = exact && (ON_Curve::Cast(t.get()) || ON_Brep::Cast(t.get()) || ON_Surface::Cast(t.get()));
            for (size_t k = 0; k < far.size() && k < 24; ++k) {
                const ON_3dPoint& p = pts[far[k].second];
                ON_3dPoint q;
                double d = far[k].first;
                bool got = false;
                if (exact) {
                    double best = ON_DBL_MAX;
                    for (const auto& t : toList) {
                        ON_3dPoint qq;
                        if (nearestPointOn(*t, p, qq) && p.DistanceTo(qq) < best) best = p.DistanceTo(qq), q = qq, got = true;
                    }
                    if (got) d = best;
                }
                if (!got) grid.nearest(p, &q);
                if (d > w.max || !w.at.IsValid()) w.max = d, w.at = p, w.there = q;
            }
            w.accuracy = exact ? std::max(dev, absTol) : dev;
            w.done = true;
            return w;
        };
        auto measure = [&](const std::shared_ptr<const ON_Geometry>& from, const std::shared_ptr<const ON_Geometry>& to) {
            return measureMany(Geoms{from}, Geoms{to});
        };
        if (req.together) {
            Geoms ga, gb;
            bool cloudA = false, cloudB = false;
            std::string idsA, idsB;
            for (const Object* o : groupA)
                if (auto g = measurable(*o)) cloudA = cloudA || ON_PointCloud::Cast(g.get()), ga.push_back(g), idsA += (idsA.empty() ? "" : ", ") + std::to_string(o->id);
            for (const Object* o : groupB)
                if (auto g = measurable(*o)) cloudB = cloudB || ON_PointCloud::Cast(g.get()), gb.push_back(g), idsB += (idsB.empty() ? "" : ", ") + std::to_string(o->id);
            Way ab, ba;
            if (!cloudB) ab = measureMany(ga, gb);
            if (!cloudA) ba = measureMany(gb, ga);
            if (cloudA && cloudB) ab = measureMany(ga, gb);
            Info r = Info::mapOf();
            r.set("check", Info::of("deviation"));
            std::vector<Info> la, lb;
            for (const Object* o : groupA) la.push_back(Info::of(double(o->id)));
            for (const Object* o : groupB) lb.push_back(Info::of(double(o->id)));
            r.set("ids", Info::listOf(la));
            r.set("against", Info::listOf(lb));
            r.set("together", Info::of(true));
            const std::string names = "[" + idsA + "] together to [" + idsB + "]";
            if (!ab.done && !ba.done) {
                r.set("summary", Info::of("not measured: nothing to measure between " + names));
                out.add(std::move(r), false, "deviation, " + names + ": not measured");
            } else {
                const Way& worst = !ba.done || (ab.done && ab.max >= ba.max) ? ab : ba;
                const size_t n = ab.n + ba.n;
                const double mean = n ? (ab.sum + ba.sum) / double(n) : 0.0;
                r.set("max", Info::of(worst.max));
                r.set("max_at", Info::of(worst.at));
                r.set("nearest_there", Info::of(worst.there));
                r.set("mean", Info::of(mean));
                if (ab.done) r.set("a_to_b_max", Info::of(ab.max)), r.set("a_to_b_mean", Info::of(ab.n ? ab.sum / double(ab.n) : 0.0));
                if (ba.done) r.set("b_to_a_max", Info::of(ba.max)), r.set("b_to_a_mean", Info::of(ba.n ? ba.sum / double(ba.n) : 0.0));
                r.set("samples", Info::of(int(n)));
                r.set("accuracy", Info::of("points spread over each object (about 4000 each) measured to the other side's meshes taken together, "
                                           "the farthest 24 made exact on curves or surfaces; within about " + fmt(std::max(ab.accuracy, ba.accuracy)) +
                                           "; both ways (a_to_b: the ids to against; max is the larger)"));
                std::string summary = "max deviation " + fmt(worst.max) + " at " + fmt(worst.at) + " (nearest there " + fmt(worst.there) + "), mean " + fmt(mean);
                if (ab.done && ba.done) summary += "; ids to against max " + fmt(ab.max) + ", against to ids max " + fmt(ba.max);
                bool pass = true;
                if (req.maxDeviation) {
                    r.set("required_max", Info::of(*req.maxDeviation));
                    pass = worst.max <= *req.maxDeviation;
                    summary += pass ? ", within " + fmt(*req.maxDeviation) : ", more than the " + fmt(*req.maxDeviation) + " allowed";
                }
                r.set("summary", Info::of(names + ": " + summary));
                out.add(std::move(r), pass, "deviation, " + names + ": " + summary);
            }
        }
        for (const auto& [a, b] : pairs) {
            const auto ga = measurable(*a), gb = measurable(*b);
            const bool cloudA = ON_PointCloud::Cast(ga.get()) != nullptr, cloudB = ON_PointCloud::Cast(gb.get()) != nullptr;
            // Both ways (the larger is the deviation); a point cloud only from its points to the other.
            Way ab, ba;
            if (!cloudB) ab = measure(ga, gb);
            if (!cloudA) ba = measure(gb, ga);
            if (cloudA && cloudB) ab = measure(ga, gb);
            Info r = Info::mapOf();
            r.set("check", Info::of("deviation"));
            r.set("ids", Info::listOf({Info::of(double(a->id)), Info::of(double(b->id))}));
            if (!ab.done && !ba.done) {
                const std::string why = "not measured: nothing to measure between objects " + std::to_string(a->id) + " and " + std::to_string(b->id);
                r.set("summary", Info::of(why));
                out.add(std::move(r), false, "deviation: " + why);
                continue;
            }
            const Way& worst = !ba.done || (ab.done && ab.max >= ba.max) ? ab : ba;
            const size_t n = ab.n + ba.n;
            const double mean = n ? (ab.sum + ba.sum) / double(n) : 0.0;
            r.set("max", Info::of(worst.max));
            r.set("max_at", Info::of(worst.at));
            r.set("nearest_there", Info::of(worst.there));
            r.set("mean", Info::of(mean));
            if (ab.done) r.set("a_to_b_max", Info::of(ab.max));
            if (ba.done) r.set("b_to_a_max", Info::of(ba.max));
            r.set("samples", Info::of(int(n)));
            r.set("accuracy", Info::of("points spread over each (about 4000) measured to the other's mesh, the farthest 24 made exact on a "
                                       "curve or surface; within about " + fmt(std::max(ab.accuracy, ba.accuracy)) +
                                       std::string(cloudA || cloudB ? "; a point cloud is measured from its points to the other object"
                                                                    : "; both ways (max is the larger); way=\"both\" gives each way apart and the sides "
                                                                      "(where the ids have too much, outside the reference, and too little)")));
            std::string summary = "max deviation " + fmt(worst.max) + " at " + fmt(worst.at) + " (nearest there " + fmt(worst.there) + "), mean " + fmt(mean);
            bool pass = true;
            if (req.maxDeviation) {
                r.set("required_max", Info::of(*req.maxDeviation));
                pass = worst.max <= *req.maxDeviation;
                summary += pass ? ", within " + fmt(*req.maxDeviation) : ", more than the " + fmt(*req.maxDeviation) + " allowed";
            }
            r.set("summary", Info::of(summary));
            out.add(std::move(r), pass, "deviation, " + std::to_string(a->id) + " to " + std::to_string(b->id) + ": " + summary);
        }
    }

    // Card SCULPT-AI-D (core/FitDeviation.h): the ids against the reference by volume, on a grid of cells.
    if (want.count("volume_diff")) {
        VolumeDiffRequest vr;
        for (const Object* a : objs)
            if (std::find(others.begin(), others.end(), a) == others.end()) vr.ours.push_back(a->id);
        for (const Object* b : others) vr.reference.push_back(b->id);
        std::string refSaid;
        if (vr.reference.empty()) {  // none given: the model's references
            for (const Object& o : doc.objects())
                if (o.reference && o.geometry && std::find(vr.ours.begin(), vr.ours.end(), o.id) == vr.ours.end()) vr.reference.push_back(o.id);
            refSaid = " (against: the model's references)";
        }
        if (vr.reference.empty()) return error("volume_diff: give against (the reference), or mark it with SetReference.");
        if (vr.ours.empty()) return error("volume_diff: the ids are all in against.");
        if (req.cell) {
            if (!(*req.cell > 0)) return error("volume_diff: cell is the cells' size, more than 0.");
            vr.cell = *req.cell;
        }
        const VolumeDiffResult vd = measureVolumeDiff(doc, vr);
        if (!vd.why.empty() && vd.cell <= 0) return error("volume_diff: " + vd.why + ".");
        Info r = Info::mapOf();
        r.set("check", Info::of("volume_diff"));
        std::vector<Info> la, lb;
        for (ObjectId id : vr.ours) la.push_back(Info::of(double(id)));
        for (ObjectId id : vr.reference) lb.push_back(Info::of(double(id)));
        r.set("ids", Info::listOf(la));
        r.set("against", Info::listOf(lb));
        r.set("cell", Info::of(vd.cell));
        r.set("ids_volume", Info::of(vd.ours));
        r.set("against_volume", Info::of(vd.reference));
        if (!vd.why.empty()) {
            r.set("summary", Info::of("not measured: " + vd.why + refSaid));
            out.add(std::move(r), false, "volume_diff: " + vd.why);
        } else {
            auto share = [&](double v) { return vd.reference > 0 ? v / vd.reference : 0.0; };
            auto percent = [&](double v) {
                char b[32];
                std::snprintf(b, sizeof b, "%.1f%%", 100 * share(v));
                return std::string(b);
            };
            r.set("common", Info::of(vd.common));
            Info more = Info::mapOf(), less = Info::mapOf();
            more.set("volume", Info::of(vd.more)), more.set("share_of_against", Info::of(share(vd.more))), more.set("places", Info::of(vd.moreRegions));
            less.set("volume", Info::of(vd.less)), less.set("share_of_against", Info::of(share(vd.less))), less.set("places", Info::of(vd.lessRegions));
            r.set("too_much", std::move(more));
            r.set("too_little", std::move(less));
            std::vector<Info> places;
            std::string largest;
            for (const VolumeDiffRegion& g : vd.regions) {
                Info x = Info::mapOf();
                x.set("kind", Info::of(g.more ? "too_much" : "too_little"));
                x.set("volume", Info::of(g.volume));
                x.set("centre", Info::of(g.centre));
                x.set("size", Info::of(ON_3dPoint(g.size)));
                x.set("thick", Info::of(g.thick));
                x.set("deepest_at", Info::of(g.deepestAt));
                places.push_back(std::move(x));
                if (places.size() <= 3)
                    largest += std::string(largest.empty() ? "" : "; ") + (g.more ? "too much " : "too little ") + fmt(g.volume) + " round " + fmt(g.centre) + " (size " +
                               fmt(ON_3dPoint(g.size)) + ", up to " + fmt(g.thick) + " thick at " + fmt(g.deepestAt) + ")";
            }
            r.set("places", Info::listOf(places));
            std::vector<Info> notes;
            for (const auto& n : vd.notes) notes.push_back(Info::of(n));
            if (!notes.empty()) r.set("notes", Info::listOf(notes));
            r.set("accuracy", Info::of("cells of " + fmt(vd.cell) + " (" + std::to_string(vd.cellsInGrid) + " in the grid), a cell counted by its middle: volumes within about a cell's "
                                       "thickness over the surface; a layer thinner than a cell shows as scattered cells (cell= makes them smaller). The places are cells of "
                                       "one kind that touch, the largest 8 listed; thick: how far the deepest cell lies from the other shape's surface, plus half a cell"));
            const std::string summary = "the ids " + fmt(vd.ours) + ", the reference " + fmt(vd.reference) + ", in common " + fmt(vd.common) + "; too much (the ids fill, the reference "
                                        "does not) " + fmt(vd.more) + " (" + percent(vd.more) + " of the reference) in " + std::to_string(vd.moreRegions) +
                                        (vd.moreRegions == 1 ? " place" : " places") + "; too little " + fmt(vd.less) + " (" + percent(vd.less) + ") in " +
                                        std::to_string(vd.lessRegions) + (vd.lessRegions == 1 ? " place" : " places") + (largest.empty() ? "" : "; largest: " + largest);
            r.set("summary", Info::of(summary + refSaid));
            out.add(std::move(r), true, "volume_diff: " + summary);
        }
    }

    // Card 61A (core/StyleFit.h): a style's recognition criteria measured on each object.
    if (want.count("style_fit")) {
        if (!req.style) return error("style_fit: give the style (style=\"restrained-industrial\", a name or a style written as JSON).");
        const std::string kind = !req.styleKind.empty() ? req.styleKind : style::kindOf(*req.style, "form");
        const style::Library* lib = style::libraryOf(kind.empty() ? "form" : kind);
        if (!lib) return error("style_fit: kind is form, arch, jewelry or vehicle (not \"" + req.styleKind + "\").");
        style::Json st;
        std::string why;
        if (!lib->resolve(*req.style, st, why)) return error("style_fit: " + why + ".");
        if (!req.styleMix.empty()) {
            style::Mix m;
            style::Json mixed;
            if (!lib->readMix(req.styleMix, m, why) || !lib->mix(st, m, mixed, why)) return error("style_fit: " + why + ".");
            st = mixed;
        }
        // Card 65A: an architectural style is measured on each building (its pieces on the Building layers, the closed
        // solids among the objects as its masses), not on each object.
        std::vector<std::pair<ObjectId, form::FitResult>> fits;
        if (lib->spec().kind == "arch") {
            for (const auto& [label, b] : arch::fit::fromDocument(doc, objs)) {
                ObjectId first = 0;
                for (const auto& p : b.parts)
                    if (!first || ObjectId(p.id) < first) first = ObjectId(p.id);
                fits.push_back({first, arch::fit::fit(b, st)});
            }
            if (fits.empty())
                for (const Object* o : objs) {
                    form::FitResult f;
                    f.style = st.str("id", "own");
                    f.error = !st.get("recognition") ? "the style lists no recognition criteria (recognition.criteria)"
                                                      : "not a building: an architectural style is measured on a building's pieces (the Building layers ArchStyle and Building Rules put them on)";
                    fits.push_back({o->id, f});
                }
        } else if (lib->spec().kind == "vehicle") {
            // Card 67A: a vehicle category is measured on each package among the objects (its parts read back), one row.
            fits = vehicleFits(doc, objs, st);
            if (fits.empty() && !objs.empty()) {
                form::FitResult f;
                f.style = st.str("id", "own");
                f.error = "not a vehicle package: a category is measured on the parts Vehicle made";
                fits.push_back({objs.front()->id, f});
            }
        } else if (lib->spec().kind == "jewelry") {
            // Card 66A: a jewelry type or style is measured on the piece the objects make together (its gems, its metal
            // parts by role, the faces JewelryStyle wrote on them), one row.
            if (!objs.empty()) {
                ObjectId first = 0;
                for (const Object* o : objs)
                    if (!first || o->id < first) first = o->id;
                fits.push_back({first, jewelry::fit::fit(jewelry::fit::fromDocument(doc, objs), st)});
            }
        } else {
            for (const Object* o : objs) fits.push_back({o->id, form::styleFit(*o->geometry, st, absTol)});
        }
        for (const auto& [rowId, fit] : fits) {
            Info r = row("style_fit", rowId);
            r.set("style", Info::of(fit.style));
            r.set("kind", Info::of(lib->spec().kind));
            if (!fit.error.empty()) {
                r.set("summary", Info::of(fit.error));
                out.add(std::move(r), false, "style_fit " + std::to_string(rowId) + ": " + fit.error);
                continue;
            }
            Info rows = Info::listOf({});
            std::string misses;
            for (const auto& c : fit.rows) {
                Info x = Info::mapOf();
                x.set("measure", Info::of(c.measure));
                x.set("pass", Info::of(c.pass));
                if (c.measured) x.set("value", Info::of(c.value));
                if (c.hasMin) x.set("min", Info::of(c.min));
                if (c.hasMax) x.set("max", Info::of(c.max));
                if (!c.what.empty()) x.set("what", Info::of(c.what));
                if (!c.miss.empty()) x.set("miss", Info::of(c.miss));
                // Card 65G: for an architectural style, what moves the measure the way it needs (the loop: add, check again).
                const std::string fix = lib->spec().kind == "arch" ? arch::lookup::remedyText(c) : std::string();
                if (!fix.empty()) x.set("try", Info::of(fix));
                rows.list.push_back(std::move(x));
                if (!c.pass) misses += (misses.empty() ? "" : "; ") + c.measure + " " + c.miss + (fix.empty() ? std::string() : " - " + fix);
            }
            r.set("criteria", std::move(rows));
            r.set("passed", Info::of(fit.passed));
            r.set("of", Info::of(fit.total()));
            const std::string summary = std::to_string(fit.passed) + " of " + std::to_string(fit.total()) + " criteria of " + fit.style + " pass" +
                                        (misses.empty() ? std::string() : " (" + misses + ")");
            r.set("summary", Info::of(summary));
            out.add(std::move(r), fit.passed == fit.total(), "style_fit " + std::to_string(rowId) + ": " + summary);
        }
    }

    // Card 67A (ModelCheckVehicle.cpp): each vehicle package among the objects.
    if (want.count("vehicle_package")) {
        std::string why;
        for (auto& r : vehicleChecks(doc, req, objs, why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }
    // Card 67B: the body surfaces as reflections show them.
    if (want.count("vehicle_surface")) {
        std::string why;
        for (auto& r : vehicleChecks(doc, req, objs, why, 1)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }
    // Card 67F: a car's anatomy (pillars, glass, bonnet, fascia, lamps, wipers, mirrors, handles, door cuts).
    if (want.count("vehicle_anatomy")) {
        std::string why;
        for (auto& r : vehicleChecks(doc, req, objs, why, 2)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }

    // Card 66E (ModelCheckJewelry.cpp): whether the objects, as one jewelry piece, can be made.
    if (want.count("jewelry_ready")) {
        std::string why;
        for (auto& r : jewelryReadyChecks(doc, req, objs, why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }

    // Card 54C (core/MeshHealth.h): a mesh's (or a solid's, SubD's, as meshed) health before it becomes an SDF: shells,
    // open and non-manifold edges, faces cutting through each other, flipped faces, open sheets and a Thickness for them.
    if (want.count("mesh_health")) {
        for (const Object* o : objs) {
            if (!o->geometry || ON_Curve::Cast(o->geometry.get()) || ON_Point::Cast(o->geometry.get()) || ON_PointCloud::Cast(o->geometry.get())) continue;
            const ON_Mesh m = meshForRemesh(*o->geometry);
            if (m.FaceCount() == 0) continue;
            const MeshHealth h = meshHealth(m);
            Info r = row("mesh_health", o->id);
            r.set("summary", Info::of(h.text()));
            r.set("shells", Info::of(h.shells));
            r.set("open_edges", Info::of(h.openEdges));
            r.set("non_manifold_edges", Info::of(h.nonManifoldEdges));
            r.set("self_intersections", Info::of(h.selfIntersections));
            r.set("flipped_shells", Info::of(h.inconsistentShells));
            r.set("open_sheets", Info::of(h.sheets));
            if (h.sheets) r.set("suggested_thickness", Info::of(h.suggestedThickness));
            r.set("how", Info::of(h.sheets ? "SDFFromObjects samples open sheets as shells (Thickness=, else the suggested one)"
                                            : "SDFFromObjects reads crossing or flipped faces by winding number (the shape they enclose)"));
            const bool ok = h.closedSolid() && h.selfIntersections == 0;
            out.add(std::move(r), ok, "mesh_health, " + objName(o->id) + ": " + h.text());
        }
    }

    // Card BASE-B (ModelCheckBase.cpp): a base surface's quality as numbers.
    // Card LIKE (ModelCheckLikeness.cpp): does it look like the reference.
    if (want.count("likeness")) {
        std::string why;
        for (auto& r : likenessChecks(doc, req, why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }

    if (want.count("base_surface")) {
        std::string why;
        for (auto& r : baseSurfaceChecks(doc, req, objs, why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }

    // Card 59E-2 (ModelCheckCurved.cpp): curved architecture.
    if (want.count("curved")) {
        std::string why;
        for (auto& r : curvedChecks(doc, req, objs, why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
    }

    // Card 35C (docs/commands/arch_objects_semantics.md): the building's requirements, read by core/ArchSemantics.
    if (want.count("building")) {
        std::string why;
        for (auto& r : arch::buildingChecks(doc, req.building.value_or(arch::BuildingRequirements{}), why)) out.add(std::move(r.row), r.pass, r.failLine);
        if (!why.empty()) return error(why);
        // Card 37E: with architecture objects, their clashes (a wall ending inside a window, a stair into a wall).
        bool anyArch = false;
        for (const Object& o : doc.objects()) anyArch = anyArch || arch::isArch(o);
        if (anyArch || (req.building && req.building->clashes)) {
            const std::vector<std::string> cl = arch::intent::clashes(doc);
            Info r = Info::mapOf();
            r.set("check", Info::of("building"));
            r.set("requirement", Info::of("no clashes"));
            Info l = Info::listOf({});
            for (const auto& c : cl) l.list.push_back(Info::of(c));
            r.set("clashes", std::move(l));
            const std::string summary = cl.empty() ? std::string("no wall ends inside a door or window, no stair runs into a wall")
                                                   : std::to_string(cl.size()) + " clash(es): " + cl.front() + (cl.size() > 1 ? " ..." : "");
            r.set("summary", Info::of(summary));
            out.add(std::move(r), cl.empty(), "building no clashes: " + summary);
        }
    }

    answer.set("pass", Info::of(out.failed.empty()));
    answer.set("summary", Info::of(std::to_string(out.total) + (out.total == 1 ? " check: " : " checks: ") + std::to_string(out.passed) + " passed, " +
                                   std::to_string(out.total - out.passed) + " failed"));
    Info failed = Info::listOf({});
    for (const auto& f : out.failed) failed.list.push_back(Info::of(f));
    answer.set("failed", std::move(failed));
    answer.set("units", Info::of(unitsName(doc.units())));
    if (!notChecked.list.empty()) answer.set("not_checked", std::move(notChecked));
    answer.set("results", std::move(out.results));
    return answer;
}

}  // namespace dn
