// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 44A (docs/commands/nodes_scatter.md, docs/commands/batch44_plan.md): points scattered on surfaces, meshes and in
// volumes, and geometry copied onto points, each copy turned, sized, chosen and coloured by the point's attributes.
// Category "Scatter". The ideas come from how several node programs describe scattering and copying in public; the
// design, names, code and words are ours.
//
//  - Scatter on Surface (scatter.surface): points on a mesh, surface, polysurface, SubD or SDF, evenly by area or by a
//    density attribute (painted on points or faces), with a minimum spacing when asked (dart throwing: candidates in a
//    fixed order, each kept when no kept point is closer than the spacing). Every point carries the normal N, the face
//    it lies on and the surface's own attributes there (numbers and vectors blended across the triangle).
//  - Scatter in Volume (scatter.volume): points inside a closed mesh, a closed polysurface or an SDF; the same spacing.
//  - Points along Curve (scatter.curve): points along curves by count or spacing, each carrying its frame (dir along the
//    curve, N up), t (0..1 by length) and which curve.
//  - Copy to Points (scatter.copy): the geometry (several: variants) placed at each point, its Z axis on the point's N
//    (or upright, turned to face N), its X axis on dir, turned by rot degrees, scaled by scale, the variant picked by
//    variant, coloured by colour. As one mesh with face attributes (merge), as separate copies with whole attributes
//    (separate), or as block instances with their block definitions (instances: drawn and baked as blocks, not solids).
//
// Everything is decided by the seed and the element numbers, never by time or threads: the same inputs give the same
// points, bit for bit.
#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <unordered_map>

#include "core/Document.h"
#include "core/Interrupt.h"
#include "core/Meshing.h"
#include "core/Sdf.h"
#include "core/Tr.h"
#include "core/nodes/Attributes.h"
#include "core/nodes/DisplayTags.h"
#include "core/nodes/KindsCommon.h"
#include "core/nodes/ModelContent.h"
#include "core/nodes/Scatter.h"

#ifndef QT_TRANSLATE_NOOP
#define QT_TRANSLATE_NOOP(scope, text) text
#endif

namespace dn::nodes::kindlib {

namespace {

using namespace dn::nodes::attr;

constexpr const char* kCat = "Scatter";
constexpr long long kMostPoints = 1000000;

// ---- numbers from the seed and the element number (splitmix64), never from the order things run in
inline std::uint64_t mix64(std::uint64_t x)
{
    x += 0x9e3779b97f4a7c15ULL;
    x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
    x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
    return x ^ (x >> 31);
}
inline double unit(std::uint64_t seed, std::uint64_t i, std::uint64_t k)
{
    return double(mix64(mix64(mix64(seed) ^ i) + k) >> 11) * (1.0 / 9007199254740992.0);
}

std::string nameIn(const Data& d)
{
    std::string n = words(d);
    while (!n.empty() && (n.front() == ' ' || n.front() == '@')) n.erase(n.begin());
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n;
}

ON_Color rampColour(double t)
{
    // blue, cyan, green, yellow, red (as Colour by Attribute)
    t = std::clamp(std::isfinite(t) ? t : 0.0, 0.0, 1.0);
    const double stops[5][3] = {{40, 70, 200}, {40, 180, 220}, {80, 190, 90}, {240, 210, 60}, {220, 60, 50}};
    const double s = t * 4;
    const int i = std::min(3, int(s));
    const double f = s - i;
    auto m = [&](int k) { return int(std::lround(stops[i][k] + (stops[i + 1][k] - stops[i][k]) * f)); };
    return ON_Color(m(0), m(1), m(2));
}

// ---- points kept apart: a hash grid of cells as large as the largest spacing
class SpacingGrid {
public:
    explicit SpacingGrid(double cell) : m_cell(cell > 0 ? cell : 1) {}
    // True when no kept point q is closer to p than (r + r_q) / 2.
    bool free(const ON_3dPoint& p, double r) const
    {
        const long long cx = cellOf(p.x), cy = cellOf(p.y), cz = cellOf(p.z);
        for (long long dx = -1; dx <= 1; ++dx)
            for (long long dy = -1; dy <= 1; ++dy)
                for (long long dz = -1; dz <= 1; ++dz) {
                    const auto it = m_cells.find(key(cx + dx, cy + dy, cz + dz));
                    if (it == m_cells.end()) continue;
                    for (int j : it->second) {
                        const double need = 0.5 * (r + m_r[size_t(j)]);
                        if (p.DistanceTo(m_p[size_t(j)]) < need) return false;
                    }
                }
        return true;
    }
    void add(const ON_3dPoint& p, double r)
    {
        m_cells[key(cellOf(p.x), cellOf(p.y), cellOf(p.z))].push_back(int(m_p.size()));
        m_p.push_back(p);
        m_r.push_back(r);
    }

private:
    long long cellOf(double v) const { return (long long)std::floor(v / m_cell); }
    static std::uint64_t key(long long x, long long y, long long z)
    {
        return (std::uint64_t(x & 0x1fffff) << 42) | (std::uint64_t(y & 0x1fffff) << 21) | std::uint64_t(z & 0x1fffff);
    }
    double m_cell;
    std::unordered_map<std::uint64_t, std::vector<int>> m_cells;
    std::vector<ON_3dPoint> m_p;
    std::vector<double> m_r;
};

// ---- a surface as triangles that remember where they came from
struct Tri {
    int v[3];
    int face = -1;  // the source's face element (a mesh's face, a brep's face); -1 unknown
};
struct Triangles {
    std::vector<ON_3dPoint> P;
    std::vector<ON_3dVector> N;
    std::vector<ON_2dPoint> UV;     // a brep's: the point's parameters on its face's surface
    std::vector<int> srcPoint;      // the source's point element at each vertex (a mesh's vertex), or -1
    std::vector<Tri> tris;
    std::shared_ptr<const ON_Brep> brep;  // set: points are put on its exact faces
};

std::shared_ptr<const ON_Brep> brepFormOf(const ON_Geometry& g)
{
    if (const auto* b = ON_Brep::Cast(&g)) return std::shared_ptr<const ON_Brep>(std::shared_ptr<const ON_Geometry>(), b);
    if (const auto* e = ON_Extrusion::Cast(&g)) return std::shared_ptr<const ON_Brep>(e->BrepForm());
    if (const auto* s = ON_Surface::Cast(&g)) return std::shared_ptr<const ON_Brep>(s->BrepForm());
    return nullptr;
}

void fromMesh(const ON_Mesh& m, Triangles& t, bool sourceNumbers)
{
    const int nv = m.VertexCount();
    t.P.resize(size_t(nv));
    for (int i = 0; i < nv; ++i) t.P[size_t(i)] = m.Vertex(i);
    t.N.assign(size_t(nv), ON_3dVector::ZeroVector);
    if (m.HasVertexNormals())
        for (int i = 0; i < nv; ++i) t.N[size_t(i)] = ON_3dVector(m.m_N[i]);
    t.srcPoint.resize(size_t(nv));
    for (int i = 0; i < nv; ++i) t.srcPoint[size_t(i)] = sourceNumbers ? i : -1;
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        t.tris.push_back({{F.vi[0], F.vi[1], F.vi[2]}, sourceNumbers ? f : -1});
        if (F.IsQuad()) t.tris.push_back({{F.vi[0], F.vi[2], F.vi[3]}, sourceNumbers ? f : -1});
    }
    if (!m.HasVertexNormals()) {  // from the triangles, area weighted
        for (const Tri& tr : t.tris) {
            const ON_3dVector n = ON_CrossProduct(t.P[size_t(tr.v[1])] - t.P[size_t(tr.v[0])], t.P[size_t(tr.v[2])] - t.P[size_t(tr.v[0])]);
            for (int k = 0; k < 3; ++k) t.N[size_t(tr.v[k])] += n;
        }
        for (auto& n : t.N) n.Unitize();
    }
}

void fromDisplayMesh(const DisplayMesh& m, Triangles& t)
{
    t.P = m.vertices;
    t.N = m.normals;
    t.N.resize(t.P.size(), ON_3dVector::ZeroVector);
    t.srcPoint.assign(t.P.size(), -1);
    for (const auto& f : m.faces) {
        t.tris.push_back({{f[0], f[1], f[2]}, -1});
        if (f[2] != f[3]) t.tris.push_back({{f[0], f[2], f[3]}, -1});
    }
}

// The surface of `g` as triangles. False with `error` for what has no surface.
bool trianglesOf(const GeomPtr& g, Triangles& t, std::string& error)
{
    if (const auto s = sdfOf(*g)) {
        SdfMeshSettings ms;
        ms.resolution = 64;
        ON_Mesh m = sdfMesh(s->tree, ms);
        m.Transform(s->toWorld);
        if (m.FaceCount() == 0) return error = tr("This SDF has no surface to scatter on."), false;
        fromMesh(m, t, false);
        return true;
    }
    if (const auto* m = ON_Mesh::Cast(g.get())) {
        if (m->FaceCount() == 0) return error = tr("This mesh has no faces."), false;
        fromMesh(*m, t, true);
        return true;
    }
    if (const auto b = brepFormOf(*g)) {
        std::vector<MeshSource> src;
        const ON_Mesh m = closedMesh(*b, meshQuality(*b, 1), nullptr, &src);
        if (m.FaceCount() == 0 || src.size() != size_t(m.VertexCount())) return error = tr("This surface could not be meshed to scatter on."), false;
        fromMesh(m, t, false);
        t.UV.resize(src.size());
        for (size_t i = 0; i < src.size(); ++i) t.UV[i] = src[i].uv;
        for (Tri& tr : t.tris) tr.face = src[size_t(tr.v[0])].face;
        t.brep = ON_Brep::Cast(g.get()) ? std::shared_ptr<const ON_Brep>(g, ON_Brep::Cast(g.get())) : b;
        return true;
    }
    if (const auto dm = cachedMesh(g)) {  // SubDs and the like: their display mesh
        if (dm->faces.empty()) return error = tr("This geometry has no faces to scatter on."), false;
        fromDisplayMesh(*dm, t);
        return true;
    }
    return error = tr("Scatter on Surface takes a mesh, surface, polysurface, SubD or SDF."), false;
}

// What a geometry carries, the density read from it per triangle, and its attributes carried to a point on a triangle.
struct SourceAttrs {
    const Triangles& t;
    AttrPtr a;
    const ON_Geometry& g;
    std::vector<ColumnPtr> point, face, whole;  // the columns carried (corners and edges are not)
    std::unique_ptr<NearestPoints> nearPoint, nearFace;
    SourceAttrs(const Triangles& tt, AttrPtr aa, const ON_Geometry& gg) : t(tt), a(std::move(aa)), g(gg)
    {
        if (!a) return;
        for (const ColumnPtr& c : a->columns) {
            if (c->domain == Domain::Point) point.push_back(c);
            else if (c->domain == Domain::Face) face.push_back(c);
            else if (c->domain == Domain::Detail) whole.push_back(c);
        }
    }
    // The point elements a triangle's corners stand for (the nearest where the triangles do not know).
    void pointsOf(const Tri& tr, int out[3])
    {
        for (int k = 0; k < 3; ++k) {
            out[k] = t.srcPoint[size_t(tr.v[k])];
            if (out[k] < 0) {
                if (!nearPoint) nearPoint = std::make_unique<NearestPoints>(elementPositions(g, Domain::Point));
                out[k] = nearPoint->nearest(t.P[size_t(tr.v[k])]);
            }
        }
    }
    int faceOf(const Tri& tr)
    {
        if (tr.face >= 0) return tr.face;
        if (!nearFace) nearFace = std::make_unique<NearestPoints>(elementPositions(g, Domain::Face));
        const ON_3dPoint c = (t.P[size_t(tr.v[0])] + t.P[size_t(tr.v[1])] + t.P[size_t(tr.v[2])]) / 3.0;
        return nearFace->nearest(c);
    }
};

// A density column's value on a triangle (a point column: the mean of its corners).
double densityOn(SourceAttrs& s, const Column& c, const Tri& tr)
{
    double d = 0;
    if (c.domain == Domain::Face) {
        const int f = s.faceOf(tr);
        d = f >= 0 && size_t(f) < c.size() ? c.numberAt(size_t(f)) : 0;
    } else if (c.domain == Domain::Point) {
        int p[3];
        s.pointsOf(tr, p);
        for (int k = 0; k < 3; ++k) d += p[k] >= 0 && size_t(p[k]) < c.size() ? c.numberAt(size_t(p[k])) : 0;
        d /= 3;
    } else if (c.size() > 0) {
        d = c.numberAt(0);
    }
    return std::isfinite(d) ? std::max(0.0, d) : 0.0;
}

struct Sample {
    int tri = 0;
    double w[3] = {1, 0, 0};
    ON_3dPoint p;
    ON_3dVector n;
};

// The point cloud of the kept samples with N, face and the source's attributes carried.
GeomPtr cloudOf(const std::vector<Sample>& kept, const Triangles& t, SourceAttrs& s)
{
    auto cloud = std::make_shared<ON_PointCloud>();
    const size_t n = kept.size();
    cloud->m_P.Reserve(int(n));
    cloud->m_N.Reserve(int(n));
    for (const Sample& k : kept) cloud->m_P.Append(k.p), cloud->m_N.Append(k.n);
    cloud->BoundingBox();
    auto attrs = std::make_shared<Attributes>();
    // The source's own: points blended across the triangle (numbers, vectors) or from its nearest corner, faces from the
    // face, the whole on every point.
    for (const ColumnPtr& c : s.point) {
        auto col = makeColumn(c->name, Domain::Point, c->type, n);
        for (size_t i = 0; i < n; ++i) {
            const Sample& k = kept[i];
            int p[3];
            s.pointsOf(t.tris[size_t(k.tri)], p);
            bool ok = true;
            for (int q = 0; q < 3; ++q) ok = ok && p[q] >= 0 && size_t(p[q]) < c->size();
            if (!ok) continue;
            if (c->type == AType::Number) {
                col->num[i] = k.w[0] * c->num[size_t(p[0])] + k.w[1] * c->num[size_t(p[1])] + k.w[2] * c->num[size_t(p[2])];
            } else if (c->type == AType::Vector) {
                col->vec[i] = k.w[0] * c->vec[size_t(p[0])] + k.w[1] * c->vec[size_t(p[1])] + k.w[2] * c->vec[size_t(p[2])];
            } else {
                const int best = k.w[0] >= k.w[1] && k.w[0] >= k.w[2] ? 0 : (k.w[1] >= k.w[2] ? 1 : 2);
                col->copyFrom(i, *c, size_t(p[best]));
            }
        }
        attrs = attrs->with(col);
    }
    for (const ColumnPtr& c : s.face) {
        auto col = makeColumn(c->name, Domain::Point, c->type, n);
        for (size_t i = 0; i < n; ++i) {
            const int f = s.faceOf(t.tris[size_t(kept[i].tri)]);
            if (f >= 0 && size_t(f) < c->size()) col->copyFrom(i, *c, size_t(f));
        }
        attrs = attrs->with(col);
    }
    for (const ColumnPtr& c : s.whole) {
        auto col = makeColumn(c->name, Domain::Point, c->type, n);
        if (c->size() > 0)
            for (size_t i = 0; i < n; ++i) col->copyFrom(i, *c, 0);
        attrs = attrs->with(col);
    }
    // The normal travels as the cloud's own normals (m_N: Element Code's N, Get Attribute N; turned with the cloud).
    auto fCol = makeColumn("face", Domain::Point, AType::Integer, n);
    for (size_t i = 0; i < n; ++i) fCol->ints[i] = t.tris[size_t(kept[i].tri)].face;
    attrs = attrs->with(fCol);
    return withAttributes(cloud, attrs);
}

// How many candidates to try for `target` points (spacing on): dart throwing stops finding room after about this many.
long long candidatesFor(long long target) { return std::min<long long>(std::max<long long>(target * 30, 2000), 6000000); }

}  // namespace

// ---------------------------------------------------------------- the kinds

namespace {

bool countIn(const Data& d, long long& count, bool zeroOk, std::string& error)
{
    count = integerOf(d);
    if (count < (zeroOk ? 0 : 1) || count > kMostPoints)
        return error = zeroOk ? tr("Count is 0 (as many as the spacing lets in) to %1.", kMostPoints) : tr("Count is 1 to %1.", kMostPoints), false;
    return true;
}

NodeKind scatterSurface()
{
    NodeKind k = kind("scatter.surface", "Scatter on Surface", kCat);
    k.inputs = {in("Geometry", Type::Geometry),      in("Count", Type::Integer, integer(200)), in("Seed", Type::Integer, integer(1)),
                maybe(in("Density", Type::Text)),     in("Spacing", Type::Number, num(0)),
                in("Spacing By Density", Type::Boolean, boolean(true))};
    k.outputs = {out("Points", Type::Geometry), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const Value* gv = a.in[0].empty() ? nullptr : &a.in[0][0];
        const auto* gp = gv ? gv->asGeometry() : nullptr;
        if (!gp || !*gp) return error = tr("Scatter on Surface takes a mesh, surface, polysurface, SubD or SDF."), false;
        const GeomPtr g = *gp;
        long long count = 0;
        const double spacing = number(a.in[4]);
        if (!std::isfinite(spacing) || spacing < 0) return error = tr("Spacing is 0 (none) or more."), false;
        if (!countIn(a.in[1], count, spacing > 0, error)) return false;
        const std::uint64_t seed = std::uint64_t(integerOf(a.in[2]));
        Triangles t;
        if (!trianglesOf(g, t, error)) return false;
        SourceAttrs src(t, attributesOf(g), *g);
        // Each triangle's share: its area times the density there.
        const std::string dname = nameIn(a.in[3]);
        const Column* dcol = nullptr;
        if (!dname.empty()) {
            dcol = src.a ? src.a->find(dname) : nullptr;
            if (!dcol) return error = tr("There is no attribute \"%1\" on this geometry to use as the density.", dname), false;
            if (dcol->type == AType::Text) return error = tr("The density %1 is text; it must be a number.", dname), false;
        }
        const size_t nt = t.tris.size();
        std::vector<double> cdf(nt + 1, 0.0), dens(nt, 1.0);
        double area = 0, dmax = 0;
        for (size_t i = 0; i < nt; ++i) {
            const Tri& tr = t.tris[i];
            const double ar = 0.5 * ON_CrossProduct(t.P[size_t(tr.v[1])] - t.P[size_t(tr.v[0])], t.P[size_t(tr.v[2])] - t.P[size_t(tr.v[0])]).Length();
            if (dcol) dens[i] = densityOn(src, *dcol, tr);
            dmax = std::max(dmax, dens[i]);
            area += ar;
            cdf[i + 1] = cdf[i] + ar * dens[i];
        }
        if (!(cdf[nt] > 0)) return error = dcol ? tr("The density %1 is 0 everywhere: nowhere to put points.", dname) : tr("The surface has no area."), false;
        const bool byDensity = dcol && spacing > 0 && yes(a.in[5]);
        // The spacing round a point: the spacing where the density is highest, up to 4 times it where it is low.
        auto radiusAt = [&](size_t tri) {
            if (!byDensity || !(dmax > 0)) return spacing;
            return spacing * std::sqrt(dmax / std::max(dens[tri], dmax / 16));
        };
        long long target = count;
        if (spacing > 0 && count == 0) target = std::min<long long>(kMostPoints, (long long)std::ceil(2 * area / (spacing * spacing)) + 1);
        const long long tries = spacing > 0 ? candidatesFor(target) : count;
        SpacingGrid grid(spacing > 0 ? spacing * (byDensity ? 4 : 1) : 1);
        std::vector<Sample> kept;
        kept.reserve(size_t(std::min<long long>(target, 200000)));
        for (long long i = 0; i < tries && (long long)kept.size() < target; ++i) {
            if ((i & 0xffff) == 0xffff && dn::interrupted()) return error = tr("Stopped."), false;
            const double pick = unit(seed, std::uint64_t(i), 0) * cdf[nt];
            size_t tri = size_t(std::upper_bound(cdf.begin() + 1, cdf.end(), pick) - cdf.begin() - 1);
            tri = std::min(tri, nt - 1);
            while (tri + 1 < nt && cdf[tri + 1] <= cdf[tri]) ++tri;  // never a triangle of no share
            const double r1 = std::sqrt(unit(seed, std::uint64_t(i), 1)), r2 = unit(seed, std::uint64_t(i), 2);
            Sample s;
            s.tri = int(tri);
            s.w[0] = 1 - r1, s.w[1] = r1 * (1 - r2), s.w[2] = r1 * r2;
            const Tri& tr = t.tris[tri];
            s.p = s.w[0] * t.P[size_t(tr.v[0])] + s.w[1] * t.P[size_t(tr.v[1])] + s.w[2] * t.P[size_t(tr.v[2])];
            s.n = s.w[0] * t.N[size_t(tr.v[0])] + s.w[1] * t.N[size_t(tr.v[1])] + s.w[2] * t.N[size_t(tr.v[2])];
            if (t.brep && tr.face >= 0 && tr.face < t.brep->m_F.Count()) {  // on the exact face
                const ON_2dPoint uv = s.w[0] * t.UV[size_t(tr.v[0])] + s.w[1] * t.UV[size_t(tr.v[1])] + s.w[2] * t.UV[size_t(tr.v[2])];
                ON_3dPoint P;
                ON_3dVector N;
                if (t.brep->m_F[tr.face].EvNormal(uv.x, uv.y, P, N)) {
                    if (ON_DotProduct(N, s.n) < 0) N = -N;
                    s.p = P, s.n = N;
                }
            }
            if (!s.n.Unitize()) s.n = ON_3dVector::ZAxis;
            if (spacing > 0) {
                const double r = radiusAt(tri);
                if (!grid.free(s.p, r)) continue;
                grid.add(s.p, r);
            }
            kept.push_back(s);
        }
        if (count > 0 && (long long)kept.size() < count)
            a.warnings.push_back(tr("Only %1 of %2 points fit at spacing %3.", (long long)kept.size(), count, toText(Value::number(spacing))));
        a.out[0].push_back(Value::geometry(cloudOf(kept, t, src)));
        a.out[1].push_back(Value::integer((long long)kept.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Points scattered on a mesh, surface, polysurface, SubD or SDF: evenly by area, or more where a density attribute is higher, kept Spacing apart when it is given; the same Seed gives the same points. Each point carries its normal N, face and the surface's attributes there"));
    return k;
}

// ---- inside a volume
struct Volume {
    std::optional<SdfObject> sdf;
    ON_Xform toTree = ON_Xform::IdentityTransformation;
    // A closed mesh: its triangles binned on a grid across y and z (a ray along +x counts its crossings).
    std::vector<ON_3dPoint> P;
    std::vector<std::array<int, 3>> tris;
    std::vector<std::vector<int>> bins;
    int gy = 1, gz = 1;
    ON_BoundingBox box;
    double depth(const ON_3dPoint& p) const { return sdf ? -sdfDistance(sdf->tree, toTree * p) : 0.0; }
    bool inside(const ON_3dPoint& p) const
    {
        if (sdf) return sdfDistance(sdf->tree, toTree * p) < 0;
        const double sy = (box.m_max.y - box.m_min.y) / gy, sz = (box.m_max.z - box.m_min.z) / gz;
        const int iy = std::clamp(int((p.y - box.m_min.y) / sy), 0, gy - 1), iz = std::clamp(int((p.z - box.m_min.z) / sz), 0, gz - 1);
        int crossings = 0;
        for (int ti : bins[size_t(iy) * size_t(gz) + size_t(iz)]) {
            const ON_3dPoint &a = P[size_t(tris[size_t(ti)][0])], &b = P[size_t(tris[size_t(ti)][1])], &c = P[size_t(tris[size_t(ti)][2])];
            // (y, z) inside the triangle's shadow on the y-z plane, half open so a shared edge counts once
            const double d = (b.y - a.y) * (c.z - a.z) - (c.y - a.y) * (b.z - a.z);
            if (std::abs(d) < 1e-300) continue;
            const double u = ((p.y - a.y) * (c.z - a.z) - (c.y - a.y) * (p.z - a.z)) / d;
            const double v = ((b.y - a.y) * (p.z - a.z) - (p.y - a.y) * (b.z - a.z)) / d;
            if (u < 0 || v < 0 || u + v >= 1) continue;
            const double x = a.x + u * (b.x - a.x) + v * (c.x - a.x);
            if (x > p.x) ++crossings;
        }
        return crossings % 2 == 1;
    }
};

bool volumeOf(const GeomPtr& g, Volume& v, std::string& error)
{
    if (auto s = sdfOf(*g)) {
        v.sdf = std::move(s);
        ON_BoundingBox b = sdfBounds(v.sdf->tree);
        if (!b.IsValid()) return error = tr("This SDF has no inside to scatter in (only endless shapes)."), false;
        ON_3dPoint corners[8];
        b.GetCorners(corners);
        for (const ON_3dPoint& c : corners) v.box.Set(v.sdf->toWorld * c, v.box.IsValid());
        v.toTree = v.sdf->toWorld.Inverse();
        return true;
    }
    ON_Mesh m;
    if (const auto* mesh = ON_Mesh::Cast(g.get())) {
        if (!mesh->IsClosed()) return error = tr("Scatter in Volume takes a closed mesh; this one is open."), false;
        m = *mesh;
    } else if (const auto b = brepFormOf(*g)) {
        if (!b->IsSolid()) return error = tr("Scatter in Volume takes a closed polysurface; this one is open."), false;
        m = closedMesh(*b, meshQuality(*b, 1));
    } else {
        return error = tr("Scatter in Volume takes a closed mesh, a closed polysurface or an SDF."), false;
    }
    if (m.FaceCount() == 0) return error = tr("Scatter in Volume takes a closed mesh, a closed polysurface or an SDF."), false;
    v.P.resize(size_t(m.VertexCount()));
    for (int i = 0; i < m.VertexCount(); ++i) v.P[size_t(i)] = m.Vertex(i), v.box.Set(v.P[size_t(i)], v.box.IsValid());
    for (int f = 0; f < m.FaceCount(); ++f) {
        const ON_MeshFace& F = m.m_F[f];
        v.tris.push_back({F.vi[0], F.vi[1], F.vi[2]});
        if (F.IsQuad()) v.tris.push_back({F.vi[0], F.vi[2], F.vi[3]});
    }
    const int g1 = std::clamp(int(std::sqrt(double(v.tris.size()) / 2)), 1, 256);
    v.gy = v.gz = g1;
    v.bins.assign(size_t(g1) * size_t(g1), {});
    const double sy = std::max(1e-12, (v.box.m_max.y - v.box.m_min.y) / g1), sz = std::max(1e-12, (v.box.m_max.z - v.box.m_min.z) / g1);
    for (size_t i = 0; i < v.tris.size(); ++i) {
        double y0 = ON_DBL_MAX, y1 = -ON_DBL_MAX, z0 = ON_DBL_MAX, z1 = -ON_DBL_MAX;
        for (int k = 0; k < 3; ++k) {
            const ON_3dPoint& p = v.P[size_t(v.tris[i][size_t(k)])];
            y0 = std::min(y0, p.y), y1 = std::max(y1, p.y), z0 = std::min(z0, p.z), z1 = std::max(z1, p.z);
        }
        const int a0 = std::clamp(int((y0 - v.box.m_min.y) / sy), 0, g1 - 1), a1 = std::clamp(int((y1 - v.box.m_min.y) / sy), 0, g1 - 1);
        const int b0 = std::clamp(int((z0 - v.box.m_min.z) / sz), 0, g1 - 1), b1 = std::clamp(int((z1 - v.box.m_min.z) / sz), 0, g1 - 1);
        for (int y = a0; y <= a1; ++y)
            for (int z = b0; z <= b1; ++z) v.bins[size_t(y) * size_t(g1) + size_t(z)].push_back(int(i));
    }
    return true;
}

NodeKind scatterVolume()
{
    NodeKind k = kind("scatter.volume", "Scatter in Volume", kCat);
    k.inputs = {in("Volume", Type::Geometry), in("Count", Type::Integer, integer(200)), in("Seed", Type::Integer, integer(1)),
                in("Spacing", Type::Number, num(0))};
    k.outputs = {out("Points", Type::Geometry), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const Value* gv = a.in[0].empty() ? nullptr : &a.in[0][0];
        const auto* gp = gv ? gv->asGeometry() : nullptr;
        if (!gp || !*gp) return error = tr("Scatter in Volume takes a closed mesh, a closed polysurface or an SDF."), false;
        const double spacing = number(a.in[3]);
        if (!std::isfinite(spacing) || spacing < 0) return error = tr("Spacing is 0 (none) or more."), false;
        long long count = 0;
        if (!countIn(a.in[1], count, spacing > 0, error)) return false;
        const std::uint64_t seed = std::uint64_t(integerOf(a.in[2]));
        Volume v;
        if (!volumeOf(*gp, v, error)) return false;
        const ON_3dVector d = v.box.Diagonal();
        long long target = count;
        if (spacing > 0 && count == 0)
            target = std::min<long long>(kMostPoints, (long long)std::ceil(2 * std::max(1e-12, d.x * d.y * d.z) / (spacing * spacing * spacing)) + 1);
        // Candidates in the box; those inside kept (and kept apart). A thin volume in a big box needs many tries.
        const long long tries = std::min<long long>(spacing > 0 ? candidatesFor(target) * 2 : std::max<long long>(target * 50, 1000), 20000000);
        SpacingGrid grid(spacing);
        std::vector<ON_3dPoint> kept;
        for (long long i = 0; i < tries && (long long)kept.size() < target; ++i) {
            if ((i & 0xffff) == 0xffff && dn::interrupted()) return error = tr("Stopped."), false;
            const ON_3dPoint p(v.box.m_min.x + d.x * unit(seed, std::uint64_t(i), 0), v.box.m_min.y + d.y * unit(seed, std::uint64_t(i), 1),
                               v.box.m_min.z + d.z * unit(seed, std::uint64_t(i), 2));
            if (!v.inside(p)) continue;
            if (spacing > 0) {
                if (!grid.free(p, spacing)) continue;
                grid.add(p, spacing);
            }
            kept.push_back(p);
        }
        if (count > 0 && (long long)kept.size() < count)
            a.warnings.push_back(tr("Only %1 of %2 points found room inside.", (long long)kept.size(), count));
        auto cloud = std::make_shared<ON_PointCloud>();
        cloud->m_P.Reserve(int(kept.size()));
        for (const ON_3dPoint& p : kept) cloud->m_P.Append(p);
        cloud->BoundingBox();
        auto attrs = std::make_shared<Attributes>();
        if (v.sdf) {
            auto dc = makeColumn("depth", Domain::Point, AType::Number, kept.size());
            for (size_t i = 0; i < kept.size(); ++i) dc->num[i] = v.depth(kept[i]);
            attrs = attrs->with(dc);
        }
        a.out[0].push_back(Value::geometry(withAttributes(cloud, attrs->empty() ? nullptr : AttrPtr(attrs))));
        a.out[1].push_back(Value::integer((long long)kept.size()));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Points scattered inside a closed mesh, closed polysurface or SDF, kept Spacing apart when it is given; the same Seed gives the same points (an SDF's points carry depth, how far inside)"));
    return k;
}

// ---- along curves
NodeKind scatterCurve()
{
    NodeKind k = kind("scatter.curve", "Points along Curve", kCat);
    k.inputs = {whole("Curves", Type::Geometry), in("Count", Type::Integer, integer(10)), in("Spacing", Type::Number, num(0)),
                in("Up", Type::Vector, vector(0, 0, 1)), in("Start", Type::Number, num(0))};
    k.outputs = {out("Points", Type::Geometry), out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        const long long count = integerOf(a.in[1]);
        const double spacing = number(a.in[2]), start = number(a.in[4]);
        ON_3dVector up = vectorOf(a.in[3]);
        if (!std::isfinite(spacing) || spacing < 0) return error = tr("Spacing is 0 (by Count) or more."), false;
        if (!(spacing > 0) && (count < 1 || count > kMostPoints)) return error = tr("Count is 1 to %1.", kMostPoints), false;
        if (!std::isfinite(start) || start < 0) return error = tr("Start is 0 or more (a length from the curve's start)."), false;
        if (!up.Unitize()) up = ON_3dVector::ZAxis;
        std::vector<ON_3dPoint> P;
        std::vector<ON_3dVector> T, N;
        std::vector<double> tt;
        std::vector<long long> which;
        long long curveNo = 0;
        for (const Value& v : a.in[0]) {
            const auto* gp = v.asGeometry();
            const ON_Curve* c = gp && *gp ? ON_Curve::Cast(gp->get()) : nullptr;
            if (!c) continue;
            // Lengths along the curve from a fine table of points (then the parameter between two of them).
            const ON_Interval dom = c->Domain();
            const int spans = std::max(1, c->SpanCount());
            const int steps = std::clamp(spans * 64, 512, 65536);
            std::vector<double> par(size_t(steps) + 1), len(size_t(steps) + 1, 0.0);
            ON_3dPoint prev = c->PointAt(dom.ParameterAt(0));
            for (int i = 0; i <= steps; ++i) {
                par[size_t(i)] = dom.ParameterAt(double(i) / steps);
                const ON_3dPoint p = c->PointAt(par[size_t(i)]);
                if (i > 0) len[size_t(i)] = len[size_t(i) - 1] + p.DistanceTo(prev);
                prev = p;
            }
            const double L = len.back();
            if (!(L > 0)) {
                ++curveNo;
                continue;
            }
            const bool closed = c->IsClosed();
            std::vector<double> at;
            if (spacing > 0) {
                for (double s = start; s <= L + 1e-9 * L && (long long)at.size() < kMostPoints; s += spacing)
                    if (!closed || s < L - 1e-9 * L || at.empty()) at.push_back(std::min(s, L));
            } else {
                const double span = L - start;
                if (span < 0) {
                    ++curveNo;
                    continue;
                }
                if (count == 1) at.push_back(start + span / 2);
                else
                    for (long long i = 0; i < count; ++i) at.push_back(start + span * double(i) / double(closed ? count : count - 1));
            }
            for (double s : at) {
                const size_t j = std::min(size_t(std::lower_bound(len.begin(), len.end(), s) - len.begin()), size_t(steps));
                double t = par[j];
                if (j > 0 && len[j] > len[j - 1]) t = par[j - 1] + (par[j] - par[j - 1]) * (s - len[j - 1]) / (len[j] - len[j - 1]);
                ON_3dVector tan = c->TangentAt(t);
                if (!tan.Unitize()) tan = ON_3dVector::XAxis;
                ON_3dVector n = up - ON_DotProduct(up, tan) * tan;
                if (!n.Unitize()) {  // the curve runs along Up here: any square direction
                    n.PerpendicularTo(tan);
                    n.Unitize();
                }
                P.push_back(c->PointAt(t));
                T.push_back(tan);
                N.push_back(n);
                tt.push_back(s / L);
                which.push_back(curveNo);
            }
            ++curveNo;
        }
        if (curveNo == 0) return error = tr("Curves takes curves."), false;
        const size_t n = P.size();
        auto cloud = std::make_shared<ON_PointCloud>();
        cloud->m_P.Reserve(int(n));
        for (size_t i = 0; i < n; ++i) cloud->m_P.Append(P[i]), cloud->m_N.Append(N[i]);
        cloud->BoundingBox();
        auto dc = makeColumn("dir", Domain::Point, AType::Vector, n);
        auto tc = makeColumn("t", Domain::Point, AType::Number, n), cc = makeColumn("curve", Domain::Point, AType::Integer, n);
        for (size_t i = 0; i < n; ++i) dc->vec[i] = T[i], tc->num[i] = tt[i], cc->ints[i] = which[i];
        const Attributes none;
        a.out[0].push_back(Value::geometry(withAttributes(cloud, none.with(dc)->with(tc)->with(cc))));
        a.out[1].push_back(Value::integer((long long)n));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Points along curves by Count or by Spacing (a length), each carrying its frame for Copy to Points: dir along the curve, its normal N square to it toward Up, t (0..1 by length) and curve (which curve)"));
    return k;
}

// ---- copies
struct Place {
    ON_3dPoint p;
    const Attributes* a = nullptr;  // the attributes it came with (null: a plain point or plane)
    size_t i = 0;                   // its element number there
    ON_3dVector normal = ON_3dVector::ZeroVector;  // the geometry's own normal there (when N is not an attribute)
    std::optional<ON_Plane> plane;  // given as a plane
};

const Column* columnOf(const Place& pl, const std::string& name)
{
    if (!pl.a || name.empty()) return nullptr;
    const Column* c = pl.a->find(name);
    return c && c->domain == Domain::Point && pl.i < c->size() ? c : nullptr;
}

bool vectorAt(const Place& pl, const std::string& name, ON_3dVector& v)
{
    const Column* c = columnOf(pl, name);
    if (!c || c->type != AType::Vector) return false;
    v = c->vec[pl.i];
    return true;
}

struct VariantSet {
    std::vector<GeomPtr> geo;
    bool allMeshes = true;
};

NodeKind copyToPoints()
{
    NodeKind k = kind("scatter.copy", "Copy to Points", kCat);
    k.inputs = {whole("Geometry", Type::Geometry),
                whole("Points", Type::Any),
                in("Orient", Type::Text, text("normal")),
                in("Normal", Type::Text, text("N")),
                in("Direction", Type::Text, text("dir")),
                in("Rotate", Type::Text, text("rot")),
                in("Scale", Type::Text, text("scale")),
                in("Variant", Type::Text, text("variant")),
                in("Colour", Type::Text, text("colour")),
                in("Size", Type::Number, num(1)),
                in("Mode", Type::Text, text("auto")),
                in("Block Name", Type::Text, text("Scatter"))};
    Port geo = out("Geometry", Type::Geometry);
    geo.list = true;
    Port defs = out("Definitions", Type::Geometry);
    defs.list = true;
    Port planes = out("Planes", Type::Plane);
    planes.list = true;
    planes.aside = true;
    k.outputs = {geo, defs, planes, out("Count", Type::Integer)};
    k.run = [](RunArgs& a, std::string& error) {
        // The variants
        VariantSet vs;
        for (const Value& v : a.in[0])
            if (const auto* g = v.asGeometry(); g && *g && !model::contentOf(v)) {
                vs.geo.push_back(*g);
                vs.allMeshes = vs.allMeshes && ON_Mesh::Cast(g->get()) != nullptr;
            }
        if (vs.geo.empty()) return error = tr("Geometry takes what to copy (several: variants, picked by the variant attribute)."), false;
        // The places
        std::vector<Place> places;
        std::vector<AttrPtr> keep;
        for (const Value& v : a.in[1]) {
            if (const ON_3dPoint* p = v.asPoint()) {
                Place pl;
                pl.p = *p;
                places.push_back(pl);
            } else if (const auto asPoint = v.asText() ? convert(v, Type::Point) : std::nullopt; asPoint && asPoint->asPoint()) {
                Place pl;  // a point typed in ("1,2,3")
                pl.p = *asPoint->asPoint();
                places.push_back(pl);
            } else if (const ON_Plane* q = v.asPlane()) {
                Place pl;
                pl.p = q->origin;
                pl.plane = *q;
                places.push_back(pl);
            } else if (const auto* g = v.asGeometry(); g && *g && !model::contentOf(v)) {
                const AttrPtr at = attributesOf(*g);
                keep.push_back(at);
                const auto pos = elementPositions(**g, Domain::Point);
                std::vector<ON_3dVector> nrm;
                if (const auto* pc = ON_PointCloud::Cast(g->get()); pc && pc->HasPointNormals()) {
                    for (int i = 0; i < pc->m_N.Count(); ++i) nrm.push_back(pc->m_N[i]);
                } else if (!ON_PointCloud::Cast(g->get()) && !ON_Point::Cast(g->get())) {
                    nrm = elementNormals(**g, Domain::Point);
                }
                for (size_t i = 0; i < pos.size(); ++i) {
                    Place pl;
                    pl.p = pos[i], pl.a = at.get(), pl.i = i;
                    if (i < nrm.size()) pl.normal = nrm[i];
                    places.push_back(pl);
                }
            }
        }
        if (places.empty()) return error = tr("Points takes points, planes, or geometry whose points carry attributes (Scatter on Surface ...)."), false;
        if ((long long)places.size() > kMostPoints) return error = tr("At most %1 copies.", kMostPoints), false;
        const std::string orient = words(a.in[2]);
        if (orient != "normal" && orient != "upright" && orient != "none")
            return error = tr("Orient is normal (the copy's Z axis on N), upright (Z stays up, X turned to N) or none (only moved)."), false;
        const std::string nName = nameIn(a.in[3]), dName = nameIn(a.in[4]), rName = nameIn(a.in[5]), sName = nameIn(a.in[6]), vName = nameIn(a.in[7]),
                          cName = nameIn(a.in[8]);
        const double size = number(a.in[9]);
        if (!std::isfinite(size) || size == 0) return error = tr("Size must be a number other than 0."), false;
        std::string mode = words(a.in[10]);
        if (mode != "auto" && mode != "merge" && mode != "separate" && mode != "instances")
            return error = tr("Mode is auto, merge (one mesh), separate (a copy each) or instances (block instances)."), false;
        if (mode == "auto") mode = vs.allMeshes ? "merge" : "instances";
        if (mode == "merge" && !vs.allMeshes) {
            a.warnings.push_back(tr("Merge joins meshes only: the copies are given separately."));
            mode = "separate";
        }
        std::string blockName = words(a.in[11]);
        if (blockName.empty()) blockName = "Scatter";

        // The colour range of a number colour attribute (over all places)
        double cLo = ON_DBL_MAX, cHi = -ON_DBL_MAX;
        bool anyColour = false;
        for (const Place& pl : places)
            if (const Column* c = columnOf(pl, cName)) {
                anyColour = true;
                if (c->type != AType::Colour) cLo = std::min(cLo, c->numberAt(pl.i)), cHi = std::max(cHi, c->numberAt(pl.i));
            }
        // The carried attributes: every point attribute of the places, by name (the first one's type).
        std::vector<std::pair<std::string, AType>> carried;
        {
            std::set<std::string> seen;
            for (const AttrPtr& at : keep)
                if (at)
                    for (const ColumnPtr& c : at->columns)
                        if (c->domain == Domain::Point && c->name != "copy" && c->name != "variant" && seen.insert(c->name).second)
                            carried.push_back({c->name, c->type});
        }

        // Each copy's frame, scale, variant and colour
        const size_t n = places.size();
        std::vector<ON_Xform> xf(n);
        std::vector<int> variant(n, 0);
        std::vector<std::optional<ON_Color>> colour(n);
        for (size_t i = 0; i < n; ++i) {
            const Place& pl = places[i];
            ON_Plane frame;
            if (pl.plane) {
                frame = *pl.plane;
            } else {
                ON_3dVector nz = ON_3dVector::ZAxis;
                if (orient == "normal") {
                    ON_3dVector v;
                    if (vectorAt(pl, nName, v) && v.Unitize()) nz = v;
                    else if (ON_3dVector w = pl.normal; w.Unitize()) nz = w;
                }
                ON_3dVector x;
                bool haveX = vectorAt(pl, dName, x);
                if (orient == "upright" && !haveX) {  // facing N across: X along N, flat
                    ON_3dVector v;
                    if (vectorAt(pl, nName, v)) x = v, haveX = true;
                    else if (!pl.normal.IsZero()) x = pl.normal, haveX = true;
                }
                if (orient == "none") nz = ON_3dVector::ZAxis, haveX = false;
                if (haveX) x = x - ON_DotProduct(x, nz) * nz;
                if (!haveX || !x.Unitize()) {
                    x = ON_3dVector::XAxis - ON_DotProduct(ON_3dVector::XAxis, nz) * nz;
                    if (!x.Unitize()) {
                        x = ON_3dVector::YAxis - ON_DotProduct(ON_3dVector::YAxis, nz) * nz;
                        x.Unitize();
                    }
                }
                frame = ON_Plane(pl.p, x, ON_CrossProduct(nz, x));
            }
            if (const Column* r = columnOf(pl, rName)) {
                const ON_3dVector axis = frame.zaxis;
                frame.Rotate(r->numberAt(pl.i) * ON_PI / 180.0, axis);
            }
            ON_3dVector s(size, size, size);
            if (const Column* c = columnOf(pl, sName)) {
                if (c->type == AType::Vector) s = ON_3dVector(size * c->vec[pl.i].x, size * c->vec[pl.i].y, size * c->vec[pl.i].z);
                else s = ON_3dVector(1, 1, 1) * (size * c->numberAt(pl.i));
            }
            ON_Xform place;
            place.Rotation(ON_Plane::World_xy, frame);
            xf[i] = place * ON_Xform::DiagonalTransformation(s.x, s.y, s.z);
            const long long nv = (long long)vs.geo.size();
            long long vi = (long long)i % nv;
            if (const Column* c = columnOf(pl, vName)) vi = c->type == AType::Integer ? c->ints[pl.i] : (long long)std::floor(c->numberAt(pl.i));
            variant[i] = int(((vi % nv) + nv) % nv);
            if (const Column* c = columnOf(pl, cName))
                colour[i] = c->type == AType::Colour ? c->col[pl.i] : rampColour(cHi > cLo ? (c->numberAt(pl.i) - cLo) / (cHi - cLo) : 0.5);
            a.out[2].push_back(Value::plane(frame));
        }
        (void)anyColour;

        // A copy's whole attributes: its number, its variant and the place's point attributes.
        auto wholeOf = [&](size_t i, AttrPtr base) -> AttrPtr {
            std::shared_ptr<const Attributes> r = base ? base : std::make_shared<Attributes>();
            for (const auto& [name, type] : carried) {
                auto col = makeColumn(name, Domain::Detail, type, 1);
                if (const Column* c = columnOf(places[i], name); c && c->type == type) col->copyFrom(0, *c, places[i].i);
                r = r->with(col);
            }
            auto copyCol = makeColumn("copy", Domain::Detail, AType::Integer, 1);
            copyCol->ints[0] = (long long)i;
            auto varCol = makeColumn("variant", Domain::Detail, AType::Integer, 1);
            varCol->ints[0] = variant[i];
            return r->with(copyCol)->with(varCol);
        };

        if (mode == "merge") {
            // One mesh: every copy's points and faces, face attributes copy, variant and the places' point attributes.
            size_t nvTotal = 0, nfTotal = 0;
            for (size_t i = 0; i < n; ++i) {
                const auto* m = ON_Mesh::Cast(vs.geo[size_t(variant[i])].get());
                nvTotal += size_t(m->VertexCount()), nfTotal += size_t(m->FaceCount());
            }
            if (nvTotal > 50000000) return error = tr("The merged mesh would have %1 points (at most 50 million): use Mode instances.", (long long)nvTotal), false;
            auto out = std::make_shared<ON_Mesh>(int(nfTotal), int(nvTotal), true, false);
            const bool anyC = std::any_of(colour.begin(), colour.end(), [](const auto& c) { return c.has_value(); });
            if (anyC) out->m_C.Reserve(int(nvTotal));
            std::vector<size_t> faceCopy;
            faceCopy.reserve(nfTotal);
            // The variants' own point and face attributes that all of them have (same name, domain and type) come along.
            std::vector<ColumnPtr> own;
            if (const AttrPtr first = attributesOf(vs.geo[0]))
                for (const ColumnPtr& c : first->columns) {
                    if (c->domain != Domain::Point && c->domain != Domain::Face) continue;
                    bool all = true;
                    for (const GeomPtr& g : vs.geo) {
                        const AttrPtr at = attributesOf(g);
                        const Column* o = at ? at->find(c->name) : nullptr;
                        all = all && o && o->domain == c->domain && o->type == c->type;
                    }
                    if (all) own.push_back(c);
                }
            std::vector<std::shared_ptr<Column>> ownCols;
            for (const ColumnPtr& c : own) ownCols.push_back(makeColumn(c->name, c->domain, c->type, c->domain == Domain::Point ? nvTotal : nfTotal));
            size_t vAt = 0, fAt = 0;
            for (size_t i = 0; i < n; ++i) {
                const GeomPtr& vg = vs.geo[size_t(variant[i])];
                const auto* m = ON_Mesh::Cast(vg.get());
                const ON_Xform& x = xf[i];
                ON_Xform nx = x;  // normals: the inverse transpose
                nx.Invert();
                nx.Transpose();
                const int base = out->VertexCount();
                for (int v = 0; v < m->VertexCount(); ++v) {
                    out->m_V.Append(ON_3fPoint(x * m->Vertex(v)));
                    if (m->HasVertexNormals()) {
                        ON_3dVector nn = nx * ON_3dVector(m->m_N[v]);
                        nn.Unitize();
                        out->m_N.Append(ON_3fVector(nn));
                    }
                    if (anyC) out->m_C.Append(colour[i].value_or(ON_Color(190, 190, 190)));
                }
                const bool flip = x.Determinant() < 0;
                for (int f = 0; f < m->FaceCount(); ++f) {
                    ON_MeshFace F = m->m_F[f];
                    for (int q = 0; q < 4; ++q) F.vi[q] += base;
                    if (flip) F.Flip();
                    out->m_F.Append(F);
                    faceCopy.push_back(i);
                }
                if (const AttrPtr at = attributesOf(vg))
                    for (size_t c = 0; c < own.size(); ++c)
                        if (const Column* src = at->find(own[c]->name)) {
                            const bool pts = src->domain == Domain::Point;
                            const size_t cnt = pts ? size_t(m->VertexCount()) : size_t(m->FaceCount());
                            for (size_t e = 0; e < cnt && e < src->size(); ++e) ownCols[c]->copyFrom((pts ? vAt : fAt) + e, *src, e);
                        }
                vAt += size_t(m->VertexCount()), fAt += size_t(m->FaceCount());
            }
            if (out->m_N.Count() != out->m_V.Count()) {
                out->m_N.Destroy();
                out->ComputeVertexNormals();
            }
            out->ComputeFaceNormals();
            out->BoundingBox();
            std::shared_ptr<const Attributes> at = std::make_shared<Attributes>();
            for (auto& c : ownCols) at = at->with(c);
            for (const auto& [name, type] : carried) {
                auto col = makeColumn(name, Domain::Face, type, nfTotal);
                for (size_t f = 0; f < nfTotal; ++f) {
                    const Place& pl = places[faceCopy[f]];
                    if (const Column* c = columnOf(pl, name); c && c->type == type) col->copyFrom(f, *c, pl.i);
                }
                at = at->with(col);
            }
            auto copyCol = makeColumn("copy", Domain::Face, AType::Integer, nfTotal), varCol = makeColumn("variant", Domain::Face, AType::Integer, nfTotal);
            for (size_t f = 0; f < nfTotal; ++f) copyCol->ints[f] = (long long)faceCopy[f], varCol->ints[f] = variant[faceCopy[f]];
            at = at->with(copyCol)->with(varCol);
            a.out[0].push_back(Value::geometry(withAttributes(out, at)));
        } else if (mode == "separate") {
            for (size_t i = 0; i < n; ++i) {
                const GeomPtr& vg = vs.geo[size_t(variant[i])];
                std::shared_ptr<ON_Geometry> c(static_cast<ON_Geometry*>(bareGeometry(vg)->Duplicate()));
                if (!c || !c->Transform(xf[i])) continue;
                if (colour[i]) display::setColour(*c, *colour[i]);
                AttrPtr own = attributesOf(vg);
                a.out[0].push_back(Value::geometry(withAttributes(c, wholeOf(i, own))));
            }
        } else {
            // Block instances: a definition for each variant used, an instance a copy.
            std::vector<ON_UUID> ids(vs.geo.size(), ON_nil_uuid);
            std::vector<char> used(vs.geo.size(), 0);
            for (int v : variant) used[size_t(v)] = 1;
            for (size_t v = 0; v < vs.geo.size(); ++v) {
                if (!used[v]) continue;
                const std::string name = vs.geo.size() == 1 ? blockName : blockName + " " + std::to_string(v + 1);
                // The same name, the same id each time (Bake puts it on the model's block of that name).
                const std::uint64_t h1 = mix64(std::hash<std::string>{}("dnurbs.scatter:" + name)), h2 = mix64(h1 ^ 0x44a);
                ON_UUID id;
                std::memcpy(&id, &h1, 8);
                std::memcpy(reinterpret_cast<unsigned char*>(&id) + 8, &h2, 8);
                id.Data3 = std::uint16_t((id.Data3 & 0x0fff) | 0x4000);
                ids[v] = id;
                auto c = std::make_shared<model::ContentObject>();
                c->kind = "block";
                c->fields["name"] = name;
                char b[64] = {};
                ON_UuidToString(id, b);
                c->fields["id"] = std::string("{") + b + "}";
                c->fields["base"] = toText(Value::point(ON_3dPoint::Origin));
                c->members.push_back(bareGeometry(vs.geo[v]));
                a.out[1].push_back(model::content(c));
            }
            for (size_t i = 0; i < n; ++i) {
                auto ref = std::make_shared<ON_InstanceRef>();
                ref->m_instance_definition_uuid = ids[size_t(variant[i])];
                ref->m_xform = xf[i];
                ON_BoundingBox bb;
                vs.geo[size_t(variant[i])]->GetBoundingBox(bb);
                bb.Transform(xf[i]);
                ref->m_bbox = bb;
                if (colour[i]) display::setColour(*ref, *colour[i]);
                a.out[0].push_back(Value::geometry(withAttributes(GeomPtr(ref), wholeOf(i, nullptr))));
            }
        }
        a.out[3].push_back(Value::integer((long long)n));
        return true;
    };
    addKindDescription(k.key, QT_TRANSLATE_NOOP("DNURBS", "Copies geometry onto points, each copy turned, sized, picked and coloured by the point's attributes (N, dir, rot, scale, variant, colour); as one mesh (merge), separate copies, or block instances that bake as blocks"));
    return k;
}

[[maybe_unused]] const bool scatterKindsAdded = addKindSource([] {
    std::vector<NodeKind> ks;
    ks.push_back(scatterSurface());
    ks.push_back(scatterVolume());
    ks.push_back(scatterCurve());
    ks.push_back(copyToPoints());
    return ks;
});

}  // namespace

}  // namespace dn::nodes::kindlib

// ---------------------------------------------------------------- drawing instances in the preview

namespace dn::nodes::scatter {

namespace {

void addMember(const std::shared_ptr<const ON_Geometry>& m, const ON_Xform& x, DisplayMesh& into, std::vector<std::shared_ptr<const ON_Curve>>& curves)
{
    if (const auto* c = ON_Curve::Cast(m.get())) {
        std::shared_ptr<ON_Curve> d(c->DuplicateCurve());
        if (d && d->Transform(x)) curves.push_back(d);
        return;
    }
    static const DisplayPrecision coarse{MeshPrecision::Coarse};
    const auto dm = cachedMesh(m, &coarse);
    if (!dm) return;
    ON_Xform nx = x;
    nx.Invert();
    nx.Transpose();
    const int base = int(into.vertices.size());
    for (size_t i = 0; i < dm->vertices.size(); ++i) {
        into.vertices.push_back(x * dm->vertices[i]);
        ON_3dVector n = i < dm->normals.size() ? nx * dm->normals[i] : ON_3dVector::ZAxis;
        n.Unitize();
        into.normals.push_back(n);
    }
    const bool flip = x.Determinant() < 0;
    for (const auto& f : dm->faces)
        into.faces.push_back(!flip           ? std::array<int, 4>{f[0] + base, f[1] + base, f[2] + base, f[3] + base}
                             : f[2] == f[3] ? std::array<int, 4>{f[0] + base, f[2] + base, f[1] + base, f[1] + base}
                                            : std::array<int, 4>{f[0] + base, f[3] + base, f[2] + base, f[1] + base});
}

}  // namespace

bool instancePreview(const std::vector<std::shared_ptr<const ON_Geometry>>& results, const Document* model, std::vector<InstanceDraw>& out)
{
    std::map<std::string, std::vector<std::shared_ptr<const ON_Geometry>>> defs;  // by id text
    auto idText = [](const ON_UUID& id) {
        char b[64] = {};
        ON_UuidToString(id, b);
        return std::string(b);
    };
    bool any = false;
    for (const auto& g : results) {
        if (const auto* c = model::ContentObject::Cast(g.get()); c && c->kind == "block") {
            const ON_UUID id = ON_UuidFromString(c->field("id").c_str());
            defs[idText(id)] = c->members;
        }
        any = any || ON_InstanceRef::Cast(g.get());
    }
    if (!any) return false;
    std::map<unsigned, size_t> byColour;  // colour (or 0xffffffff: none) -> out index
    auto membersOf = [&](const ON_UUID& id, std::vector<std::pair<std::shared_ptr<const ON_Geometry>, ON_Xform>>& list, const ON_Xform& x, int depth,
                         auto&& self) -> void {
        if (depth > 1) return;
        if (const auto it = defs.find(idText(id)); it != defs.end()) {
            for (const auto& m : it->second) {
                if (const auto* r = ON_InstanceRef::Cast(m.get())) self(r->m_instance_definition_uuid, list, x * r->m_xform, depth + 1, self);
                else list.push_back({m, x});
            }
            return;
        }
        if (!model) return;
        if (const BlockDefinition* b = model->block(id))
            for (const BlockMember& m : b->members) {
                if (!m.object.geometry) continue;
                if (const auto* r = ON_InstanceRef::Cast(m.object.geometry.get())) self(r->m_instance_definition_uuid, list, x * r->m_xform, depth + 1, self);
                else list.push_back({m.object.geometry, x});
            }
    };
    for (const auto& g : results) {
        const auto* r = ON_InstanceRef::Cast(g.get());
        if (!r) continue;
        ON_Color c;
        const bool coloured = display::colourOf(*r, c);
        const unsigned key = coloured ? unsigned(c) & 0xffffffu : 0xffffffffu;
        auto it = byColour.find(key);
        if (it == byColour.end()) {
            InstanceDraw d;
            d.mesh = std::make_shared<DisplayMesh>();
            d.coloured = coloured;
            d.colour = c;
            out.push_back(std::move(d));
            it = byColour.emplace(key, out.size() - 1).first;
        }
        std::vector<std::pair<std::shared_ptr<const ON_Geometry>, ON_Xform>> list;
        membersOf(r->m_instance_definition_uuid, list, r->m_xform, 0, membersOf);
        for (const auto& [m, x] : list) addMember(m, x, *out[it->second].mesh, out[it->second].curves);
    }
    return true;
}

}  // namespace dn::nodes::scatter
