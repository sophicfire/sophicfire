// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 51A: floors cut out of free forms (core/arch/Floors.h).
#include "core/arch/Floors.h"
#include "core/DesignOptions.h"  // card 51C

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

#include "core/Contour.h"
#include "core/CurveMath.h"
#include "core/Meshing.h"
#include "core/SubD.h"
#include "core/Tr.h"
#include "core/arch/ArchObjectModel.h"

namespace dn::arch::floors {

using detail::Item;
using detail::Model;
using urban::Pt;
using urban::Ring;

namespace {

constexpr const char* kLowKey = "sophicfire.low_headroom_of";

std::string fmt(double v, const char* f = "%.9g")
{
    char b[48];
    std::snprintf(b, sizeof b, f, std::abs(v) < 1e-12 ? 0.0 : v);
    return b;
}

double ringLength(const Ring& r)
{
    double l = 0;
    for (size_t i = 0; i < r.size(); ++i) l += r[i].DistanceTo(r[(i + 1) % r.size()]);
    return l;
}

double perimeterOf(const Region& g)
{
    double l = ringLength(g.outer);
    for (const auto& h : g.holes) l += ringLength(h);
    return l;
}

// ---- sections

// A closed curve's points (polylines as they are; others divided finely: about `step` apart, 24 to 4000 pieces).
bool curveRing(const ON_Curve& c, double step, Ring& out)
{
    out.clear();
    ON_SimpleArray<ON_3dPoint> poly;
    if (c.IsPolyline(&poly) >= 4) {
        for (int i = 0; i + 1 < poly.Count(); ++i) out.push_back(Pt(poly[i].x, poly[i].y));
        return out.size() >= 3;
    }
    double len = 0;
    len = arcLength(c, c.Domain().Min(), c.Domain().Max());
    if (!(len > 0)) return false;
    // Each span divided on its own (kinks stay corners).
    ON_SimpleArray<double> spans;
    const int sc = c.SpanCount();
    spans.SetCapacity(sc + 1);
    spans.SetCount(sc + 1);
    if (sc < 1 || !c.GetSpanVector(spans.Array())) {
        spans.SetCount(2);
        spans[0] = c.Domain().Min();
        spans[1] = c.Domain().Max();
    }
    const int total = std::clamp(int(std::ceil(len / step)), 24, 4000);
    const int per = std::max(1, total / std::max(1, spans.Count() - 1));
    for (int s = 0; s + 1 < spans.Count(); ++s) {
        const double a = spans[s], b = spans[s + 1];
        if (!(b > a)) continue;
        // A straight span needs its ends only.
        ON_Interval d(a, b);
        const ON_3dPoint p0 = c.PointAt(a), p1 = c.PointAt(b), pm = c.PointAt(d.Mid());
        const ON_3dPoint q1 = c.PointAt(d.ParameterAt(0.25)), q3 = c.PointAt(d.ParameterAt(0.75));
        const ON_Line ln(p0, p1);
        const double off = std::max({ln.DistanceTo(pm), ln.DistanceTo(q1), ln.DistanceTo(q3)});
        const int n = off <= 1e-9 * std::max(1.0, len) ? 1 : per;
        for (int i = 0; i < n; ++i) {
            const ON_3dPoint p = c.PointAt(d.ParameterAt(double(i) / n));
            out.push_back(Pt(p.x, p.y));
        }
    }
    return out.size() >= 3;
}

struct VKey {
    double x, y, z;
    bool operator==(const VKey& o) const { return x == o.x && y == o.y && z == o.z; }
};
struct VHash {
    size_t operator()(const VKey& k) const
    {
        const std::hash<double> h;
        return h(k.x) ^ (h(k.y) * 31) ^ (h(k.z) * 131);
    }
};

// Where z = zc cuts a mesh: its closed loops (open ones counted in `open`).
std::vector<Ring> sliceMesh(const ON_Mesh& mesh, double zc, int& open)
{
    std::vector<Ring> out;
    const int nv = mesh.VertexCount();
    if (nv < 3) return out;
    // Vertices at one place are one vertex.
    std::unordered_map<VKey, int, VHash> weld;
    std::vector<int> vid(static_cast<size_t>(nv));
    std::vector<ON_3dPoint> pos;
    for (int i = 0; i < nv; ++i) {
        const ON_3dPoint p = mesh.Vertex(i);
        auto [it, fresh] = weld.emplace(VKey{p.x, p.y, p.z}, int(pos.size()));
        if (fresh) pos.push_back(p);
        vid[size_t(i)] = it->second;
    }
    auto above = [&](int v) { return pos[size_t(v)].z >= zc; };
    auto edgeKey = [](int a, int b) { return a < b ? (std::uint64_t(a) << 32) | std::uint64_t(b) : (std::uint64_t(b) << 32) | std::uint64_t(a); };
    std::unordered_map<std::uint64_t, int> pointOf;  // edge -> crossing point index
    std::vector<Pt> pts;
    auto crossing = [&](int a, int b) {
        const std::uint64_t k = edgeKey(a, b);
        if (auto it = pointOf.find(k); it != pointOf.end()) return it->second;
        const ON_3dPoint &A = pos[size_t(a)], &B = pos[size_t(b)];
        const double t = (zc - A.z) / (B.z - A.z);
        pts.push_back(Pt(A.x + t * (B.x - A.x), A.y + t * (B.y - A.y)));
        pointOf[k] = int(pts.size()) - 1;
        return int(pts.size()) - 1;
    };
    std::vector<std::vector<int>> nbr;
    auto link = [&](int p, int q) {
        if (p == q) return;
        const size_t need = size_t(std::max(p, q)) + 1;
        if (nbr.size() < need) nbr.resize(need);
        nbr[size_t(p)].push_back(q);
        nbr[size_t(q)].push_back(p);
    };
    auto triangle = [&](int a, int b, int c) {
        const int v[3] = {a, b, c};
        int cut[2], n = 0;
        for (int e = 0; e < 3 && n < 2; ++e) {
            const int p = v[e], q = v[(e + 1) % 3];
            if (p == q) continue;
            if (above(p) != above(q)) cut[n++] = crossing(p, q);
        }
        if (n == 2) link(cut[0], cut[1]);
    };
    for (int f = 0; f < mesh.FaceCount(); ++f) {
        const ON_MeshFace& F = mesh.m_F[f];
        const int a = vid[size_t(F.vi[0])], b = vid[size_t(F.vi[1])], c = vid[size_t(F.vi[2])], d = vid[size_t(F.vi[3])];
        triangle(a, b, c);
        if (F.IsQuad()) triangle(a, c, d);
    }
    nbr.resize(pts.size());
    std::vector<char> used(pts.size(), 0);
    for (size_t s = 0; s < pts.size(); ++s) {
        if (used[s] || nbr[s].empty()) continue;
        Ring r;
        int prev = -1, cur = int(s);
        bool closed = false;
        while (true) {
            used[size_t(cur)] = 1;
            r.push_back(pts[size_t(cur)]);
            int next = -1;
            for (int q : nbr[size_t(cur)])
                if (q != prev && (!used[size_t(q)] || (q == int(s) && r.size() > 2))) {
                    next = q;
                    break;
                }
            if (next < 0) break;
            if (next == int(s)) {
                closed = true;
                break;
            }
            prev = cur;
            cur = next;
        }
        if (closed && r.size() >= 3) out.push_back(std::move(r));
        else ++open;
    }
    return out;
}

// A SubD's surface mesh, made once per SubD (keyed by its print).
std::shared_ptr<const ON_Mesh> subdMesh(const ON_SubD& s)
{
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<const ON_Mesh>> cache;
    const std::string k = printOf(s);
    std::lock_guard<std::mutex> g(lock);
    if (auto it = cache.find(k); it != cache.end()) return it->second;
    auto m = std::make_shared<ON_Mesh>(subdSurfaceMesh(s, std::min(3, std::max(2, subdDisplayLevels(s)))));
    if (cache.size() > 16) cache.clear();
    cache[k] = m;
    return m;
}

// Card 59G: a closed polysurface's fine mesh (deviation a quarter of the section step), for a cut that does not close.
std::shared_ptr<const ON_Mesh> brepMesh(const ON_Brep& b, double step)
{
    static std::mutex lock;
    static std::map<std::string, std::shared_ptr<const ON_Mesh>> cache;
    const std::string k = printOf(b) + ":" + fmt(step);
    std::lock_guard<std::mutex> g(lock);
    if (auto it = cache.find(k); it != cache.end()) return it->second;
    MeshSettings s;
    s.maxDeviation = 0.25 * step, s.maxAngle = 4;
    int lost = 0;
    auto m = std::make_shared<ON_Mesh>(closedMesh(b, s, &lost));
    if (lost > 0 || m->FaceCount() == 0 || !m->IsClosed()) m.reset();
    if (cache.size() > 16) cache.clear();
    cache[k] = m;
    return m;
}

// The rings where z cuts one mass; `open` counts sections that did not close.
std::vector<Ring> massRings(const ON_Geometry& g, double z, double tol, double step, int& open)
{
    std::vector<Ring> rings;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return sliceMesh(*m, z, open);
    if (const ON_SubD* s = ON_SubD::Cast(&g)) {
        const auto m = subdMesh(*s);
        return m ? sliceMesh(*m, z, open) : rings;
    }
    std::unique_ptr<ON_Brep> own;
    const ON_Brep* b = ON_Brep::Cast(&g);
    if (!b)
        if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) {
            own.reset(e->BrepForm());
            b = own.get();
        }
    if (!b) return rings;
    ON_Plane pl = ON_Plane::World_xy;
    pl.origin.z = z;
    pl.UpdateEquation();
    const PlaneCut cut = cutWithPlane({b}, pl, tol);
    int openHere = 0;
    for (const auto& c : cut.curves) {
        if (!c) continue;
        if (!c->IsClosed()) {
            ++openHere;
            continue;
        }
        Ring r;
        if (curveRing(*c, step, r)) rings.push_back(urban::simplify(r, tol));
    }
    // Card 59G: a closed solid whose cut does not close (a FlowLoft solid: one face round the seam and two caps; scoring
    // 59E-2 had BuildingFromMass refuse it, "no plan at its foot") is cut on its fine mesh instead.
    if ((openHere > 0 || rings.empty()) && b->IsSolid())
        if (const auto m = brepMesh(*b, step)) {
            int meshOpen = 0;
            auto mr = sliceMesh(*m, z, meshOpen);
            if (!mr.empty() && meshOpen == 0) return mr;
        }
    open += openHere;
    return rings;
}

// A closed ring with the points left out that lie within `dev` of the line through their neighbours kept (Douglas and
// Peucker's way, from the two points farthest apart): a section sampled finely keeps its shape (and its area to a few
// parts in ten thousand) with a slab of a hundred faces, not of a thousand.
Ring thinned(const Ring& r, double dev)
{
    const size_t n = r.size();
    if (n < 8 || !(dev > 0)) return r;
    size_t a = 0, b = 0;
    double far = -1;
    for (size_t i = 0; i < n; ++i)
        if (const double d = r[0].DistanceTo(r[i]); d > far) far = d, b = i;
    far = -1;
    for (size_t i = 0; i < n; ++i)
        if (const double d = r[b].DistanceTo(r[i]); d > far) far = d, a = i;
    std::vector<char> keep(n, 0);
    keep[a] = keep[b] = 1;
    // Index i to j going forward round the ring.
    std::vector<std::pair<size_t, size_t>> todo{{a, b}, {b, a}};
    while (!todo.empty()) {
        const auto [i, j] = todo.back();
        todo.pop_back();
        const size_t span = (j + n - i) % n;
        if (span < 2) continue;
        double worst = -1;
        size_t at = i;
        for (size_t k = 1; k < span; ++k) {
            const size_t q = (i + k) % n;
            const double d = urban::distToSegment(r[q], r[i], r[j]);
            if (d > worst) worst = d, at = q;
        }
        if (worst > dev) {
            keep[at] = 1;
            todo.push_back({i, at});
            todo.push_back({at, j});
        }
    }
    Ring out;
    for (size_t i = 0; i < n; ++i)
        if (keep[i]) out.push_back(r[i]);
    return out.size() >= 3 ? out : r;
}

// Closed rings into regions: a ring inside an odd number of others is a hole of the smallest one holding it.
std::vector<Region> regionsOf(std::vector<Ring> rings)
{
    std::vector<Region> out;
    rings.erase(std::remove_if(rings.begin(), rings.end(), [](const Ring& r) { return r.size() < 3 || std::abs(urban::signedArea(r)) <= 0; }), rings.end());
    std::vector<int> depth(rings.size(), 0), parent(rings.size(), -1);
    std::vector<double> area(rings.size());
    for (size_t i = 0; i < rings.size(); ++i) area[i] = std::abs(urban::signedArea(rings[i]));
    for (size_t i = 0; i < rings.size(); ++i)
        for (size_t j = 0; j < rings.size(); ++j) {
            if (i == j || area[j] <= area[i]) continue;
            if (urban::inRing(rings[j], urban::centroid(rings[i])) || urban::inRing(rings[j], rings[i][0])) {
                ++depth[i];
                if (parent[i] < 0 || area[j] < area[size_t(parent[i])]) parent[i] = int(j);
            }
        }
    std::map<size_t, size_t> regionOf;
    for (size_t i = 0; i < rings.size(); ++i)
        if (depth[i] % 2 == 0) {
            if (urban::signedArea(rings[i]) < 0) std::reverse(rings[i].begin(), rings[i].end());
            regionOf[i] = out.size();
            out.push_back(Region{rings[i], {}});
        }
    for (size_t i = 0; i < rings.size(); ++i)
        if (depth[i] % 2 == 1 && parent[i] >= 0)
            if (auto it = regionOf.find(size_t(parent[i])); it != regionOf.end()) {
                if (urban::signedArea(rings[i]) > 0) std::reverse(rings[i].begin(), rings[i].end());
                out[it->second].holes.push_back(rings[i]);
            }
    return out;
}

bool inAny(const std::vector<Region>& rs, const Pt& p)
{
    for (const auto& r : rs)
        if (r.contains(p)) return true;
    return false;
}

double epsOf(const std::vector<Region>& rs, double tol)
{
    std::vector<Pt> all;
    for (const auto& r : rs) {
        all.insert(all.end(), r.outer.begin(), r.outer.end());
        for (const auto& h : r.holes) all.insert(all.end(), h.begin(), h.end());
    }
    return std::max(tol * 0.5, urban::epsFor(all));
}

ON_BoundingBox boxOf(const std::vector<const ON_Geometry*>& masses)
{
    ON_BoundingBox box;
    for (const ON_Geometry* g : masses)
        if (g) box.Union(g->BoundingBox());
    return box;
}

}  // namespace

// ================================================================================================== cutting

bool isMass(const ON_Geometry& g)
{
    if (const ON_Brep* b = ON_Brep::Cast(&g)) return b->IsSolid();
    if (const ON_Extrusion* e = ON_Extrusion::Cast(&g)) return e->IsSolid();
    if (const ON_SubD* s = ON_SubD::Cast(&g)) return s->FaceCount() > 0;
    if (const ON_Mesh* m = ON_Mesh::Cast(&g)) return m->FaceCount() > 0;
    return false;
}

std::string printOf(const ON_Geometry& g)
{
    ON__UINT32 crc = 0;
    if (const ON_Brep* b = ON_Brep::Cast(&g)) crc = b->DataCRC(0);
    else if (const ON_Mesh* m = ON_Mesh::Cast(&g)) crc = m->DataCRC(0);
    else {
        ON_Write3dmBufferArchive a(0, 0, 0, 0);
        if (a.WriteObject(g)) crc = ON_CRC32(0, a.SizeOfArchive(), a.Buffer());
    }
    const ON_BoundingBox box = g.BoundingBox();
    return std::string(g.ClassId() ? g.ClassId()->ClassName() : "?") + ":" + fmt(double(crc), "%.0f") + ":" + fmt(box.m_min.z) + ":" + fmt(box.m_max.z);
}

std::vector<Region> sectionAt(const std::vector<const ON_Geometry*>& masses, double z, double tol, std::string* why)
{
    const ON_BoundingBox box = boxOf(masses);
    if (!box.IsValid() || z <= box.m_min.z || z >= box.m_max.z) return {};
    const double step = std::max(tol * 20, box.Diagonal().Length() / 800);
    std::vector<std::vector<Region>> each;
    int open = 0;
    for (const ON_Geometry* g : masses) {
        if (!g) continue;
        const ON_BoundingBox b = g->BoundingBox();
        if (!b.IsValid() || z <= b.m_min.z || z >= b.m_max.z) continue;
        auto rings = massRings(*g, z, tol, step, open);
        const double dev = std::max(tol * 5, box.Diagonal().Length() / 20000);
        for (auto& r : rings) r = thinned(r, dev);
        auto rs = regionsOf(std::move(rings));
        if (!rs.empty()) each.push_back(std::move(rs));
    }
    if (open && why) *why = tr("%1 sections did not close (a mass with a gap) and were left out", std::to_string(open));
    if (each.empty()) return {};
    if (each.size() == 1) return each[0];
    // Several masses: their regions together.
    std::vector<Region> all;
    for (auto& rs : each) all.insert(all.end(), rs.begin(), rs.end());
    std::vector<urban::Seg> segs;
    for (const auto& r : all) urban::addSegments(r, segs);
    return urban::regionWhere(segs, epsOf(all, tol), [&](const Pt& p) { return inAny(all, p); });
}

FloorCut cutFloor(const std::vector<const ON_Geometry*>& masses, double z, double zNext, const CutSettings& s, double tol)
{
    FloorCut fc;
    fc.z = z;
    const double storey = std::isfinite(zNext) ? zNext - z : std::numeric_limits<double>::infinity();
    // A storey lower than the cut height is cut halfway up.
    fc.cutAt = z + std::min(s.cut, storey / 2);
    std::vector<Region> F = sectionAt(masses, fc.cutAt, tol, &fc.why);
    if (F.empty()) return fc;
    const double unit = s.unit > 0 ? s.unit : 1000;  // model units in a metre
    const double minArea = 0.04 * unit * unit;        // smaller pieces are slivers of the cut, not floors
    std::sort(F.begin(), F.end(), [](const Region& a, const Region& b) { return a.area() > b.area(); });
    const bool allLow = storey - s.thickness < s.headroom - tol;
    std::vector<Region> H;
    if (!allLow) H = sectionAt(masses, z + s.headroom, tol);
    for (const Region& r : F) {
        Piece p;
        p.region = r;
        p.area = r.area();
        if (p.area < minArea) continue;
        p.perimeter = perimeterOf(r);
        if (allLow) {
            p.low = {r};
        } else {
            std::vector<urban::Seg> segs;
            urban::addSegments(r, segs);
            for (const auto& h : H) urban::addSegments(h, segs);
            const double eps = epsOf({r}, tol);
            auto low = urban::regionWhere(segs, eps, [&](const Pt& q) { return r.contains(q) && !inAny(H, q); });
            // Slivers between two sections of the same wall (sampled at other points) are not low parts.
            const double minWidth = 0.05 * unit, minLow = 0.01 * unit * unit;
            for (auto& g : low) {
                const double a = g.area(), per = perimeterOf(g);
                if (a < minLow || (per > 0 && 2 * a / per < minWidth)) continue;
                p.low.push_back(std::move(g));
            }
        }
        for (const auto& g : p.low) p.lowArea += g.area();
        p.lowArea = std::min(p.lowArea, p.area);
        fc.pieces.push_back(std::move(p));
    }
    return fc;
}

// ================================================================================================== in a document

namespace {

using detail::flag;
using detail::num;
using detail::str;

double metre(const Document& doc) { return ON::UnitScale(ON::LengthUnitSystem::Meters, doc.units()); }

std::vector<std::string> keysOf(const json::Value* v)
{
    std::vector<std::string> out;
    if (v && v->isArray())
        for (const auto& k : v->items)
            if (k.isString()) out.push_back(k.s);
    return out;
}
json::Value keysValue(const std::vector<std::string>& ks)
{
    json::Value a = json::Value::array();
    for (const auto& k : ks) a.push(json::Value::string(k));
    return a;
}

// A mass object's print, kept per geometry (geometry never changes in place: an edit replaces it).
std::string massPrint(const Object& o)
{
    static std::mutex lock;
    static std::map<const ON_Geometry*, std::pair<std::weak_ptr<const ON_Geometry>, std::string>> cache;
    std::lock_guard<std::mutex> g(lock);
    auto it = cache.find(o.geometry.get());
    if (it != cache.end() && it->second.first.lock() == o.geometry) return it->second.second;
    if (cache.size() > 256)
        for (auto i = cache.begin(); i != cache.end();) i = i->second.first.expired() ? cache.erase(i) : std::next(i);
    const std::string p = printOf(*o.geometry);
    cache[o.geometry.get()] = {o.geometry, p};
    return p;
}

struct LevelInfo {
    std::string key, name;
    double z = 0, zNext = std::numeric_limits<double>::infinity();
};

std::vector<LevelInfo> levelsOf(const Model& m)
{
    std::vector<LevelInfo> out;
    for (const auto& L : m.levels) out.push_back({L.key, m.items[L.item].name.empty() ? detail::label(m, L.item) : m.items[L.item].name, L.elev, std::numeric_limits<double>::infinity()});
    std::sort(out.begin(), out.end(), [](const LevelInfo& a, const LevelInfo& b) { return a.z < b.z; });
    for (size_t i = 0; i + 1 < out.size(); ++i) out[i].zNext = out[i + 1].z;
    return out;
}
const LevelInfo* levelIn(const std::vector<LevelInfo>& ls, const std::string& key)
{
    for (const auto& l : ls)
        if (l.key == key) return &l;
    return nullptr;
}

// ---- card OPT-AREA: design options on one plot
// Every scheme (51C) makes its own levels and they are all shared, so the levels of several options stand on one plot
// at once, interleaved (or at the same heights). A floor's storey is its level up to the next level of its own scheme:
// a level whose every user (the mass floors and other architecture objects standing on it) sits in options this floor's
// scheme is not in is no ceiling for it. Without this, option B's levels 0.4 m over option A's made A's floors "low
// headroom" (counted 0), and the option comparison lost the earlier options' floor areas.
using Scheme = std::map<int, int>;  // group -> option of the objects (shared objects add nothing)

// `user` stands in `mine`'s scheme: every option it is in is one `mine` is in too.
bool within(const Scheme& user, const Scheme& mine)
{
    for (const auto& [g, o] : user)
        if (auto it = mine.find(g); it == mine.end() || it->second != o) return false;
    return true;
}

struct Schemes {
    std::function<options::Where(const Object&)> where;   // null: no design options in the document
    std::map<std::string, std::vector<Scheme>> levelUsers;  // level key -> the schemes of what stands on it
};

// The options a set of masses sits in (a group whose masses sit in two of its options says nothing).
Scheme schemeOfMasses(const Document& doc, const Schemes& S, const std::vector<std::string>& massKeys)
{
    Scheme out;
    if (!S.where) return out;
    std::set<int> mixed;
    for (const auto& k : massKeys) {
        const Object* o = byKey(doc, k);
        if (!o) continue;
        const options::Where w = S.where(*o);
        if (w.shared()) continue;
        if (auto it = out.find(w.group); it != out.end() && it->second != w.option) mixed.insert(w.group);
        else out[w.group] = w.option;
    }
    for (int g : mixed) out.erase(g);
    return out;
}

Scheme schemeOfObject(const Schemes& S, const Object& o)
{
    Scheme out;
    if (!S.where) return out;
    const options::Where w = S.where(o);
    if (!w.shared()) out[w.group] = w.option;
    return out;
}

Schemes schemesOf(const Document& doc, const Model& m)
{
    Schemes S;
    S.where = options::whereFn(doc);
    if (!S.where) return S;
    std::map<std::string, std::string> levelByName;
    for (const auto& L : m.levels) levelByName[L.name] = L.key;
    for (const Item& it : m.items) {
        if (it.d.kind == Kind::Level) continue;
        std::string lk = str(it.d, "level");
        if (lk.empty()) continue;
        if (auto n = levelByName.find(lk); n != levelByName.end() && !m.byKey.count(lk)) lk = n->second;
        const Object* o = m.doc->find(it.id);
        if (!o) continue;
        Scheme sc = schemeOfObject(S, *o);
        if (isMassSlab(it.d)) {
            const Scheme ms = schemeOfMasses(doc, S, keysOf(it.d.params.get("masses")));
            for (const auto& [g, op] : ms) sc[g] = op;
        }
        S.levelUsers[lk].push_back(std::move(sc));
    }
    return S;
}

// The levels as one scheme sees them: each level's next one is the next level above (more than 10 mm up) that is a
// level of this scheme: one with nothing on it, one of `own` (the levels being cut now), or one with a user in it.
std::vector<LevelInfo> levelsFor(const Document& doc, const std::vector<LevelInfo>& all, const Schemes& S, const Scheme& mine,
                                 const std::set<std::string>& own = {})
{
    const double slack = mm(doc, 10);
    auto ceiling = [&](const LevelInfo& L) {
        if (!S.where || own.count(L.key)) return true;
        auto it = S.levelUsers.find(L.key);
        if (it == S.levelUsers.end() || it->second.empty()) return true;
        for (const Scheme& u : it->second)
            if (within(u, mine)) return true;
        return false;
    };
    std::vector<LevelInfo> out = all;
    for (size_t i = 0; i < out.size(); ++i) {
        out[i].zNext = std::numeric_limits<double>::infinity();
        for (size_t j = i + 1; j < all.size(); ++j)
            if (all[j].z > all[i].z + slack && ceiling(all[j])) {
                out[i].zNext = all[j].z;
                break;
            }
    }
    return out;
}

// Masses split by scheme: masses in two options of one group are never cut together (each option's with the shared
// ones and the other groups'), so a floor never mixes two schemes.
std::vector<std::vector<size_t>> splitBySchemes(const Document& doc, const Schemes& S, const std::vector<std::string>& massKeys)
{
    std::vector<std::vector<size_t>> sets(1);
    for (size_t i = 0; i < massKeys.size(); ++i) sets[0].push_back(i);
    if (!S.where) return sets;
    std::vector<options::Where> w(massKeys.size());
    for (size_t i = 0; i < massKeys.size(); ++i)
        if (const Object* o = byKey(doc, massKeys[i])) w[i] = S.where(*o);
    for (bool again = true; again;) {
        again = false;
        std::vector<std::vector<size_t>> next;
        for (const auto& set : sets) {
            // The first group with masses in two of its options here.
            int group = -1;
            std::map<int, std::set<int>> opts;
            for (size_t i : set)
                if (!w[i].shared()) opts[w[i].group].insert(w[i].option);
            for (const auto& [g, os] : opts)
                if (os.size() > 1) {
                    group = g;
                    break;
                }
            if (group < 0) {
                next.push_back(set);
                continue;
            }
            again = true;
            for (int op : opts[group]) {
                std::vector<size_t> part;
                for (size_t i : set)
                    if (w[i].group != group || w[i].option == op) part.push_back(i);
                next.push_back(std::move(part));
            }
        }
        sets = std::move(next);
    }
    return sets;
}

std::string cutSignature(const std::vector<std::string>& prints, const LevelInfo& L, const CutSettings& s)
{
    std::string sig;
    for (const auto& p : prints) sig += p + ";";
    sig += fmt(L.z) + ";" + (std::isfinite(L.zNext) ? fmt(L.zNext) : std::string("top")) + ";" + fmt(s.cut) + ";" + fmt(s.headroom) + ";" + fmt(s.thickness);
    return sig;
}

CutSettings settingsOf(const Document& doc, const Data& d)
{
    CutSettings s;
    s.unit = metre(doc);
    s.cut = num(d, "cut", 1.2 * s.unit);
    s.headroom = num(d, "headroom", 2.2 * s.unit);
    s.thickness = std::max(0.0, num(d, "thickness", 0.2 * s.unit));
    return s;
}

// The slab's points and loop counts for a piece at height z; its seed a point well inside (outside its holes).
void setPiece(Data& d, const Piece& p, double z)
{
    std::vector<ON_3dPoint> pts;
    json::Value counts = json::Value::array();
    counts.push(json::Value::number(double(p.region.outer.size())));
    for (const auto& q : p.region.outer) pts.emplace_back(q.x, q.y, z);
    for (const auto& h : p.region.holes) {
        counts.push(json::Value::number(double(h.size())));
        for (const auto& q : h) pts.emplace_back(q.x, q.y, z);
    }
    d.pts = std::move(pts);
    d.params.set("loops", std::move(counts));
    // A seed inside the outline and outside the holes: try the centre, then points across the box.
    Pt seed = pointInside(p.region.outer);
    if (!p.region.contains(seed)) {
        ON_BoundingBox box;
        for (const auto& q : p.region.outer) box.Set(ON_3dPoint(q.x, q.y, 0), box.IsValid());
        double best = -1;
        for (int a = 1; a < 12; ++a)
            for (int b = 1; b < 12; ++b) {
                const Pt q(box.m_min.x + a / 12.0 * (box.m_max.x - box.m_min.x), box.m_min.y + b / 12.0 * (box.m_max.y - box.m_min.y));
                if (!p.region.contains(q)) continue;
                double dmin = urban::distToRing(p.region.outer, q);
                for (const auto& h : p.region.holes) dmin = std::min(dmin, urban::distToRing(h, q));
                if (dmin > best) best = dmin, seed = q;
            }
    }
    json::Value s = json::Value::array();
    s.push(json::Value::number(seed.x));
    s.push(json::Value::number(seed.y));
    d.params.set("seed", std::move(s));
}

void setFacts(Data& d, const Piece& p, const FloorCut& fc, const std::string& sig)
{
    d.facts.set("cut_sig", json::Value::string(sig));
    d.facts.set("cut_at", json::Value::number(fc.cutAt));
    d.facts.set("cut_area", json::Value::number(p.area));
    d.facts.set("low_area", json::Value::number(p.lowArea));
    d.facts.set("area", json::Value::number(p.counted()));
    d.facts.set("perimeter", json::Value::number(p.perimeter));
}

std::optional<Pt> seedOf(const Data& d)
{
    const json::Value* s = d.params.get("seed");
    if (s && s->isArray() && s->items.size() == 2 && s->items[0].isNumber() && s->items[1].isNumber()) return Pt(s->items[0].n, s->items[1].n);
    if (!d.pts.empty()) return Pt(d.pts[0].x, d.pts[0].y);
    return std::nullopt;
}

// The light-tone mesh drawn over a floor's low part (a plain object kept with its slab).
std::unique_ptr<ON_Mesh> lowMesh(const std::vector<Region>& low, double z)
{
    auto mesh = std::make_unique<ON_Mesh>();
    for (const auto& g : low) {
        std::vector<std::vector<ON_2dPoint>> holes(g.holes.begin(), g.holes.end());
        std::vector<ON_2dPoint> used;
        const auto tris = triangulatePolygon(g.outer, holes, used);
        const int base = mesh->VertexCount();
        for (const auto& q : used) mesh->SetVertex(mesh->VertexCount(), ON_3dPoint(q.x, q.y, z));
        for (const auto& t : tris) mesh->SetTriangle(mesh->FaceCount(), base + t[0], base + t[1], base + t[2]);
    }
    if (mesh->FaceCount() == 0) return nullptr;
    mesh->ComputeVertexNormals();
    return mesh;
}

void dropLowOf(Document& doc, const std::set<std::string>& slabKeys)
{
    std::vector<ObjectId> gone;
    for (const Object& o : doc.objects()) {
        ON_wString v;
        if (o.geometry && o.geometry->GetUserString(ON_wString(kLowKey), v) && slabKeys.count(std::string(ON_String(v).Array() ? ON_String(v).Array() : "")))
            gone.push_back(o.id);
    }
    for (ObjectId id : gone) doc.remove(id);
}

void addLow(Document& doc, const std::string& slabKey, const std::string& name, int layer, const std::vector<Region>& low, double z)
{
    if (low.empty()) return;
    auto mesh = lowMesh(low, z);
    if (!mesh) return;
    mesh->SetUserString(ON_wString(kLowKey), ON_wString(slabKey.c_str()));
    const ObjectId id = doc.add(*mesh, layer);
    if (!id) return;
    doc.setObjectColor(id, ON_Color(238, 230, 211));  // a light sand tone: there, but not counted
    doc.setObjectName(id, name);
}

std::string levelLabel(const LevelInfo* L) { return L ? L->name : std::string("?"); }

}  // namespace

std::string areaText(const Document& doc, double area)
{
    const double m = metre(doc);
    return fmt(area / (m * m), "%.1f") + " m2";
}

bool isMassSlab(const Data& d) { return d.kind == Kind::Slab && str(d, "mode") == "mass"; }

// ================================================================================================== recut

void recut(Document& doc, Model& m, Report& rep)
{
    // The low-headroom marks whose slab is gone go too.
    {
        std::set<std::string> live;
        for (const Item& it : m.items)
            if (isMassSlab(it.d)) live.insert(it.key);
        std::set<std::string> orphans;
        for (const Object& o : doc.objects()) {
            ON_wString v;
            if (!o.geometry || !o.geometry->GetUserString(ON_wString(kLowKey), v)) continue;
            const ON_String s(v);
            const std::string k = s.Array() ? s.Array() : "";
            if (!live.count(k)) orphans.insert(k);
        }
        if (!orphans.empty()) dropLowOf(doc, orphans);
    }
    std::map<std::string, std::vector<size_t>> groups;  // masses | level -> items
    for (size_t i = 0; i < m.items.size(); ++i)
        if (isMassSlab(m.items[i].d)) {
            const auto ms = keysOf(m.items[i].d.params.get("masses"));
            std::string g;
            for (const auto& k : ms) g += k + ",";
            groups[g + "|" + str(m.items[i].d, "level")].push_back(i);
        }
    if (groups.empty()) return;
    detail::resolveLevels(m);
    const auto levels = levelsOf(m);
    const Schemes schemes = schemesOf(doc, m);  // card OPT-AREA: each scheme's floors up to its own next level
    std::set<size_t> gone;
    std::vector<Item> added;
    std::set<std::string> lowRedo;
    struct LowPlan {
        std::string key, name;
        int layer = 0;
        std::vector<Region> low;
        double z = 0;
    };
    std::vector<LowPlan> lows;
    struct Change {
        double before = 0, after = 0, z = 0;
        bool had = false;
    };
    std::map<std::string, Change> changes;  // level name -> totals
    for (auto& [gk, items] : groups) {
        const Data& d0 = m.items[items[0]].d;
        const auto seen = levelsFor(doc, levels, schemes, schemeOfMasses(doc, schemes, keysOf(d0.params.get("masses"))));
        const LevelInfo* L = levelIn(seen, str(d0, "level"));
        if (!L) continue;  // its level is gone: kept as it is
        std::vector<const ON_Geometry*> masses;
        std::vector<std::string> prints;
        bool missing = false;
        for (const auto& k : keysOf(d0.params.get("masses"))) {
            const Object* o = byKey(doc, k);
            if (!o || !o->geometry) {
                missing = true;
                continue;
            }
            masses.push_back(o->geometry.get());
            prints.push_back(massPrint(*o));
        }
        if (masses.empty()) {
            for (size_t i : items)
                if (m.items[i].before.facts.str("mass_gone").empty()) {
                    rep.notes.push_back(tr("%1: its mass is gone; it keeps its last outline.", detail::label(m, i)));
                    m.items[i].d.facts.set("mass_gone", json::Value::string("yes"));
                }
            continue;
        }
        (void)missing;
        const CutSettings s = settingsOf(doc, d0);
        const std::string sig = cutSignature(prints, *L, s);
        bool same = true;
        for (size_t i : items) same = same && m.items[i].before.facts.str("cut_sig") == sig && !m.items[i].before.moved;
        if (same) continue;
        const FloorCut fc = cutFloor(masses, L->z, L->zNext, s, m.tol);
        if (!fc.why.empty()) rep.notes.push_back(levelLabel(L) + ": " + fc.why + ".");
        Change& ch = changes[L->name];
        ch.z = L->z;
        for (size_t i : items) ch.before += m.items[i].before.facts.num("area", 0), ch.had = ch.had || !m.items[i].before.facts.str("cut_sig").empty();
        // Each slab keeps the piece holding its seed (else the nearest piece left).
        std::vector<int> pieceOf(items.size(), -1);
        std::vector<char> taken(fc.pieces.size(), 0);
        for (size_t s2 = 0; s2 < items.size(); ++s2) {
            const auto seed = seedOf(m.items[items[s2]].d);
            if (!seed) continue;
            for (size_t p = 0; p < fc.pieces.size(); ++p)
                if (!taken[p] && fc.pieces[p].region.contains(*seed)) {
                    pieceOf[s2] = int(p), taken[p] = 1;
                    break;
                }
        }
        for (size_t s2 = 0; s2 < items.size(); ++s2) {
            if (pieceOf[s2] >= 0) continue;
            const auto seed = seedOf(m.items[items[s2]].d);
            double best = 1e300;
            for (size_t p = 0; p < fc.pieces.size(); ++p) {
                if (taken[p]) continue;
                const double dd = seed ? urban::distToRing(fc.pieces[p].region.outer, *seed) : 0;
                if (dd < best) best = dd, pieceOf[s2] = int(p);
            }
            if (pieceOf[s2] >= 0) taken[size_t(pieceOf[s2])] = 1;
        }
        for (size_t s2 = 0; s2 < items.size(); ++s2) {
            Item& it = m.items[items[s2]];
            lowRedo.insert(it.key);
            if (pieceOf[s2] < 0) {
                rep.notes.push_back(fc.pieces.empty() ? tr("%1: the mass gives nothing on %2 now; its slab was taken out.", detail::label(m, items[s2]), L->name)
                                                      : tr("%1: its piece of %2 is gone (the pieces joined); its slab was taken out.", detail::label(m, items[s2]), L->name));
                doc.remove(it.id);
                rep.removed.push_back(it.id);
                gone.insert(items[s2]);
                continue;
            }
            const Piece& p = fc.pieces[size_t(pieceOf[s2])];
            setPiece(it.d, p, L->z);
            setFacts(it.d, p, fc, sig);
            it.d.moved = false;
            ch.after += p.counted();
            const Object* o = doc.find(it.id);
            lows.push_back({it.key, (it.name.empty() ? L->name : it.name) + " " + tr("low headroom"), o ? o->layer : -1, p.low, L->z});
        }
        // Pieces no slab took: new slabs like the others.
        int extra = 0;
        for (size_t p = 0; p < fc.pieces.size(); ++p) {
            if (taken[p]) continue;
            Data nd = d0;
            nd.sig.clear();
            nd.moved = false;
            nd.facts = json::Value::object();
            setPiece(nd, fc.pieces[p], L->z);
            setFacts(nd, fc.pieces[p], fc, sig);
            ON_Point stand(ON_3dPoint(fc.pieces[p].region.outer[0].x, fc.pieces[p].region.outer[0].y, L->z));
            Data sd = nd;
            sd.facts = json::Value::object();
            setData(stand, sd);
            const Object* o0 = doc.find(m.items[items[0]].id);
            const ObjectId id = doc.add(stand, o0 ? o0->layer : -1);
            if (!id) continue;
            const std::string name = tr("%1 floor", L->name) + " " + std::to_string(items.size() + size_t(++extra));
            doc.setObjectName(id, name);
            Item ni;
            ni.id = id;
            ni.key = key(doc.find(id)->uuid);
            ni.name = name;
            ni.d = nd;
            ni.before = sd;
            added.push_back(ni);
            rep.made.push_back(id);
            ch.after += fc.pieces[p].counted();
            rep.notes.push_back(tr("%1: the mass parts in two here; a new slab %2.", L->name, name));
            lows.push_back({ni.key, name + " " + tr("low headroom"), o0 ? o0->layer : -1, fc.pieces[p].low, L->z});
        }
    }
    // The low-headroom marks of the slabs cut again: made again.
    if (!lowRedo.empty()) dropLowOf(doc, lowRedo);
    const double eps = mm(doc, 2);
    for (const auto& lp : lows) addLow(doc, lp.key, lp.name, lp.layer, lp.low, lp.z + eps);
    if (!gone.empty() || !added.empty()) {
        std::vector<Item> kept;
        for (size_t i = 0; i < m.items.size(); ++i)
            if (!gone.count(i)) kept.push_back(std::move(m.items[i]));
        for (auto& a : added) kept.push_back(std::move(a));
        m.items = std::move(kept);
        m.byKey.clear();
        for (size_t i = 0; i < m.items.size(); ++i) m.byKey[m.items[i].key] = i;
    }
    // Which floors' areas changed, by how much.
    std::vector<std::pair<double, std::string>> lines;
    const double m2 = metre(doc) * metre(doc), tiny = 0.05 * m2;
    for (const auto& [name, c] : changes) {
        if (!c.had || std::abs(c.after - c.before) <= tiny) continue;
        const double d = (c.after - c.before) / m2;
        lines.push_back({c.z, name + " " + fmt(c.before / m2, "%.1f") + " -> " + fmt(c.after / m2, "%.1f") + " m2 (" + (d > 0 ? "+" : "") + fmt(d, "%.1f") + ")"});
    }
    std::sort(lines.begin(), lines.end());
    if (!lines.empty()) {
        std::string s = tr("Floor areas changed: ");
        for (size_t i = 0; i < lines.size() && i < 8; ++i) s += (i ? "; " : "") + lines[i].second;
        if (lines.size() > 8) s += tr("; and %1 more floors", std::to_string(lines.size() - 8));
        rep.notes.push_back(s + ".");
    }
}

// ================================================================================================== rooms on floors

namespace {

// A curve in plan as segments.
void curveSegs(const ON_Curve& c, double step, std::vector<urban::Seg>& segs)
{
    ON_SimpleArray<ON_3dPoint> poly;
    std::vector<Pt> pts;
    if (c.IsPolyline(&poly) >= 2) {
        for (int i = 0; i < poly.Count(); ++i) pts.push_back(Pt(poly[i].x, poly[i].y));
    } else {
        double len = 0;
        len = arcLength(c, c.Domain().Min(), c.Domain().Max());
        const int n = std::clamp(int(std::ceil(len / step)), 8, 400);
        for (int i = 0; i <= n; ++i) {
            const ON_3dPoint p = c.PointAt(c.Domain().ParameterAt(double(i) / n));
            pts.push_back(Pt(p.x, p.y));
        }
    }
    for (size_t i = 0; i + 1 < pts.size(); ++i)
        if (pts[i].DistanceTo(pts[i + 1]) > 0) segs.push_back({pts[i], pts[i + 1]});
}

// The region of a mass slab item (outline and holes from its points).
Region slabRegion(const Data& d)
{
    Region g;
    const auto loops = detail::loopsOf(d);
    for (size_t k = 0; k < loops.size(); ++k) {
        Ring r;
        for (const auto& q : loops[k]) r.push_back(Pt(q.x, q.y));
        if (r.size() < 3) continue;
        if (k == 0) {
            if (urban::signedArea(r) < 0) std::reverse(r.begin(), r.end());
            g.outer = r;
        } else {
            if (urban::signedArea(r) > 0) std::reverse(r.begin(), r.end());
            g.holes.push_back(r);
        }
    }
    return g;
}

// One loop for a region with holes: each hole joined to the outline by a cut there and back.
Ring bridged(const Region& g)
{
    Ring out = g.outer;
    for (const auto& h : g.holes) {
        if (h.empty() || out.empty()) continue;
        size_t bi = 0, bo = 0;
        double best = 1e300;
        for (size_t i = 0; i < h.size(); ++i)
            for (size_t o = 0; o < out.size(); ++o)
                if (const double d = h[i].DistanceTo(out[o]); d < best) best = d, bi = i, bo = o;
        Ring next(out.begin(), out.begin() + long(bo) + 1);
        for (size_t k = 0; k <= h.size(); ++k) next.push_back(h[(bi + k) % h.size()]);
        next.insert(next.end(), out.begin() + long(bo), out.end());
        out = std::move(next);
    }
    return out;
}

// The faces the slab's outline, the walls and the dividers make, each with its region.
std::vector<Region> floorFaces(const Model& m, const Data& slab, const std::vector<std::vector<ON_2dPoint>>& wallSolids)
{
    const Region g = slabRegion(slab);
    if (g.outer.size() < 3) return {};
    std::vector<urban::Seg> segs;
    urban::addSegments(g, segs);
    ON_BoundingBox box;
    for (const auto& q : g.outer) box.Set(ON_3dPoint(q.x, q.y, 0), box.IsValid());
    box.m_min.z = -1, box.m_max.z = 1;
    for (const auto& w : wallSolids) {
        bool near = false;
        for (const auto& q : w) near = near || box.IsPointIn(ON_3dPoint(q.x, q.y, 0));
        if (!near) continue;
        Ring r(w.begin(), w.end());
        urban::addSegments(r, segs);
    }
    const double step = std::max(m.tol * 20, box.Diagonal().Length() / 400);
    for (const auto& k : keysOf(slab.params.get("dividers")))
        if (const Object* o = byKey(*m.doc, k))
            if (const ON_Curve* c = ON_Curve::Cast(o->geometry.get())) curveSegs(*c, step, segs);
    // Worked out once for the same lines (rooms are resolved at every step's end).
    std::uint64_t h = 1469598103934665603ull;
    auto mix = [&h](double v) {
        std::uint64_t b;
        std::memcpy(&b, &v, sizeof b);
        h = (h ^ b) * 1099511628211ull;
    };
    for (const auto& sg : segs) mix(sg.a.x), mix(sg.a.y), mix(sg.b.x), mix(sg.b.y);
    for (const auto& w : wallSolids) mix(double(w.size()));
    static std::mutex lock;
    static std::map<std::uint64_t, std::vector<Region>> cache;
    {
        std::lock_guard<std::mutex> gl(lock);
        if (auto it = cache.find(h); it != cache.end()) return it->second;
    }
    std::vector<Pt> all(g.outer.begin(), g.outer.end());
    const double eps = std::max(m.tol * 0.5, urban::epsFor(all));
    urban::Arrangement arr(segs, eps);
    std::vector<int> label(size_t(arr.faceCount()), -1);
    for (int f = 0; f < arr.faceCount(); ++f) {
        const Pt& q = arr.faceInside(f);
        bool inWall = false;
        for (const auto& w : wallSolids) inWall = inWall || insideLoop(w, q);
        if (g.contains(q) && !inWall) label[size_t(f)] = f;
    }
    auto byLabel = arr.dissolve(label, arr.faceCount());
    std::vector<Region> out;
    for (auto& rs : byLabel)
        for (auto& r : rs) out.push_back(std::move(r));
    std::lock_guard<std::mutex> gl(lock);
    if (cache.size() > 512) cache.clear();
    cache[h] = out;
    return out;
}

}  // namespace

bool floorRoomAt(const Model& m, const std::string& level, const std::vector<std::vector<ON_2dPoint>>& wallSolids, const ON_2dPoint& seed,
                 std::vector<ON_2dPoint>& outline, double& area)
{
    for (const Item& it : m.items) {
        if (!isMassSlab(it.d) || str(it.d, "level") != level) continue;
        const Region g = slabRegion(it.d);
        if (g.outer.size() < 3 || !g.contains(seed)) continue;
        for (const Region& f : floorFaces(m, it.d, wallSolids))
            if (f.contains(seed)) {
                outline = bridged(f);
                area = f.area();
                return true;
            }
        return false;
    }
    return false;
}

// ================================================================================================== making floors

Result makeFloors(Document& doc, const Request& r)
{
    Result res;
    const double M = metre(doc);
    std::vector<const ON_Geometry*> masses;
    std::vector<std::string> massKeys;
    for (ObjectId id : r.masses) {
        const Object* o = doc.find(id);
        if (!o || !o->geometry) continue;
        if (!isMass(*o->geometry) || isArch(*o)) continue;
        masses.push_back(o->geometry.get());
        massKeys.push_back(key(o->uuid));
    }
    if (masses.empty()) {
        res.why = tr("select one or more closed masses (polysurfaces, extrusions, SubD or meshes)");
        return res;
    }
    const ON_BoundingBox box = boxOf(masses);
    std::vector<std::string> dividerKeys;
    for (ObjectId id : r.dividers)
        if (const Object* o = doc.find(id); o && ON_Curve::Cast(o->geometry.get())) dividerKeys.push_back(key(o->uuid));
    CutSettings s = r.cut;
    s.unit = M;
    s.thickness = r.slabThickness;
    if (!(s.cut > 0) || !(s.headroom > 0)) {
        res.why = tr("Cut and Headroom are heights above the floor (more than 0)");
        return res;
    }
    // Levels: the ones given, or new ones stacked from the ground.
    std::vector<std::string> levelKeys = r.levels;
    if (r.makeLevels) {
        if (!(r.first > 0) || !(r.typical > 0)) {
            res.why = tr("First and Typical are storey heights (more than 0)");
            return res;
        }
        std::set<std::string> names;
        for (const Object& o : doc.objects())
            if (kindOf(o) == Kind::Level) names.insert(o.name);
        const double margin = 2 * M;
        const std::vector<ON_3dPoint> rect = {ON_3dPoint(box.m_min.x - margin, box.m_min.y - margin, 0), ON_3dPoint(box.m_max.x + margin, box.m_max.y + margin, 0)};
        // Card 58H (batch58_scores item 23): each building numbers its own levels from 1F; when another building's
        // levels are there already, these are "B2 1F", "B2 2F" ... (they used to go on as "Level 30").
        std::string prefix;
        if (names.count("1F"))
            for (int b = 2; b < 10000; ++b)
                if (!names.count("B" + std::to_string(b) + " 1F")) {
                    prefix = "B" + std::to_string(b) + " ";
                    break;
                }
        double e = r.ground;
        const int most = r.count > 0 ? r.count : 300;
        for (int k = 0; k < most; ++k) {
            const double storey = k == 0 ? r.first : r.typical;
            // A floor with no headroom left under the masses' top is no floor: new levels stop below it.
            if (r.count <= 0 && e + std::max(s.headroom, std::min(s.cut, storey / 2)) >= box.m_max.z) break;
            json::Value p = json::Value::object();
            p.set("elevation", json::Value::number(e));
            p.set("storey_height", json::Value::number(storey));
            const std::string nm = prefix + std::to_string(k + 1) + "F";
            if (!names.count(nm)) p.set("name", json::Value::string(nm));
            std::vector<ON_3dPoint> pts = rect;
            for (auto& q : pts) q.z = e;
            std::string why;
            const ObjectId id = create(doc, Kind::Level, p, pts, &why);
            if (!id) {
                res.why = why;
                return res;
            }
            res.levels.push_back(id);
            levelKeys.push_back(key(doc.find(id)->uuid));
            e += storey;
        }
        if (levelKeys.empty()) {
            res.why = tr("the masses do not reach above the ground level");
            return res;
        }
    }
    Model m = detail::readModel(doc, false);
    detail::resolveLevels(m);
    const auto levels = levelsOf(m);
    if (levelKeys.empty())
        for (const auto& L : levels) levelKeys.push_back(L.key);
    if (levelKeys.empty()) {
        res.why = tr("there are no levels: give Ground=, First=, Typical= (and Count=) or make 35A levels first");
        return res;
    }
    std::vector<const LevelInfo*> todo;
    for (const auto& k : levelKeys)
        if (const LevelInfo* L = levelIn(levels, k)) todo.push_back(L);
    std::sort(todo.begin(), todo.end(), [](auto* a, auto* b) { return a->z < b->z; });
    std::vector<ObjectId> made;
    std::vector<std::string> lines;
    double total = 0, lowTotal = 0;
    struct LowLater {
        ObjectId id;
        std::string name;
        std::vector<Region> low;
        double z;
    };
    std::vector<LowLater> lowLater;
    // Card OPT-AREA: masses in different options of a group are cut apart, and each set's storeys end at its own
    // scheme's next level (the levels cut now are all its own).
    const Schemes schemes = schemesOf(doc, m);
    std::set<std::string> own;
    for (const LevelInfo* L : todo) own.insert(L->key);
    const auto massSets = splitBySchemes(doc, schemes, massKeys);
    std::map<std::string, size_t> emptyOn;
    for (const auto& set : massSets) {
        std::vector<const ON_Geometry*> setMasses;
        std::vector<std::string> setKeys, prints;
        for (size_t i : set) setMasses.push_back(masses[i]), setKeys.push_back(massKeys[i]), prints.push_back(massPrint(*byKey(doc, massKeys[i])));
        const auto seen = levelsFor(doc, levels, schemes, schemeOfMasses(doc, schemes, setKeys), own);
        for (const LevelInfo* L0 : todo) {
            const LevelInfo* L = levelIn(seen, L0->key);
            if (!L) continue;
            const FloorCut fc = cutFloor(setMasses, L->z, L->zNext, s, doc.absoluteTolerance());
            if (fc.pieces.empty()) {
                if (++emptyOn[L->name] == massSets.size()) res.empty.push_back(L->name);
                continue;
            }
            const std::string sig = cutSignature(prints, *L, s);
            double area = 0, low = 0, per = 0;
            for (size_t p = 0; p < fc.pieces.size(); ++p) {
                Data d;
                d.kind = Kind::Slab;
                d.params.set("level", json::Value::string(L->key));
                d.params.set("mode", json::Value::string("mass"));
                d.params.set("masses", keysValue(setKeys));
                d.params.set("cut", json::Value::number(s.cut));
                d.params.set("headroom", json::Value::number(s.headroom));
                d.params.set("thickness", json::Value::number(r.slabThickness));
                d.params.set("top_offset", json::Value::number(0));
                d.params.set("grow", json::Value::number(0));
                if (!dividerKeys.empty()) d.params.set("dividers", keysValue(dividerKeys));
                setPiece(d, fc.pieces[p], L->z);
                setFacts(d, fc.pieces[p], fc, sig);
                ON_Point stand(d.pts[0]);
                setData(stand, d);
                const ObjectId id = doc.add(stand, -1);
                if (!id) continue;
                const std::string name = tr("%1 floor", L->name) + (fc.pieces.size() > 1 ? " " + std::to_string(p + 1) : std::string());
                doc.setObjectName(id, name);
                made.push_back(id);
                res.slabs.push_back(id);
                area += fc.pieces[p].counted(), low += fc.pieces[p].lowArea, per += fc.pieces[p].perimeter;
                lowLater.push_back({id, name + " " + tr("low headroom"), fc.pieces[p].low, L->z});
                // Rooms: one on each part the dividers (and 35A walls) make.
                if (r.rooms) {
                    Model mm2 = detail::readModel(doc, false);
                    detail::resolve(mm2);
                    std::vector<std::vector<ON_2dPoint>> solids = detail::wallPlans(mm2, L->key);
                    const auto faces = floorFaces(mm2, d, solids);
                    int n = 0;
                    for (const Region& f : faces) {
                        if (f.area() < 1.0 * M * M) continue;  // a scrap under a square metre is no room
                        Data rd;
                        rd.kind = Kind::Room;
                        rd.params.set("level", json::Value::string(L->key));
                        rd.params.set("mode", json::Value::string("walls"));
                        rd.params.set("use", json::Value::string(r.use));
                        Pt q = pointInside(f.outer);
                        if (!f.contains(q)) {
                            // a point inside away from the holes
                            Piece tmp;
                            tmp.region = f;
                            Data t;
                            setPiece(t, tmp, 0);
                            if (auto sd = seedOf(t)) q = *sd;
                        }
                        rd.pts = {ON_3dPoint(q.x, q.y, L->z)};
                        ON_Point rs(rd.pts[0]);
                        setData(rs, rd);
                        const ObjectId rid = doc.add(rs, -1);
                        if (!rid) continue;
                        const std::string rn = L->name + " " + (r.use.empty() ? tr("room") : r.use) + " " + std::to_string(++n);
                        doc.setObjectName(rid, rn);
                        res.rooms.push_back(rid);
                    }
                }
            }
            total += area, lowTotal += low;
            std::string line = tr("%1 (%2): %3", L->name, fmt(L->z / M, "%+.2f") + " m", areaText(doc, area));
            if (fc.pieces.size() > 1) line += tr(" in %1 pieces", std::to_string(fc.pieces.size()));
            if (low > 0) line += tr(", %1 under %2 m clear height", areaText(doc, low), fmt(s.headroom / M, "%.2f"));
            line += tr(", perimeter %1 m", fmt(per / M, "%.1f"));
            lines.push_back(line);
        }
    }
    if (res.slabs.empty()) {
        res.why = tr("the masses give nothing on the levels (%1 levels tried)", std::to_string(todo.size()));
        return res;
    }
    // Made from their data (and the rooms closed by the new outlines).
    Report rep = update(doc);
    for (ObjectId id : made)
        if (const Object* o = doc.find(id); !o || ON_Point::Cast(o->geometry.get())) {
            if (o) doc.remove(id);
            res.slabs.erase(std::remove(res.slabs.begin(), res.slabs.end(), id), res.slabs.end());
        }
    std::vector<ObjectId> rooms;
    for (ObjectId id : res.rooms)
        if (const Object* o = doc.find(id); o && !ON_Point::Cast(o->geometry.get())) rooms.push_back(id);
        else if (o) doc.remove(id);
    res.rooms = rooms;
    for (const auto& l : lowLater)
        if (const Object* o = doc.find(l.id)) addLow(doc, key(o->uuid), l.name, o->layer, l.low, l.z + mm(doc, 2));
    res.ok = true;
    res.said = tr("FloorsFromMass: %1 slabs on %2 levels, %3 counted", std::to_string(res.slabs.size()), std::to_string(lines.size()), areaText(doc, total));
    if (lowTotal > 0) res.said += tr(" (and %1 under %2 m clear height, listed apart)", areaText(doc, lowTotal), fmt(s.headroom / M, "%.2f"));
    if (!res.rooms.empty()) res.said += tr(", %1 rooms", std::to_string(res.rooms.size()));
    res.said += tr("; cut %1 m above each floor.", fmt(s.cut / M, "%.2f"));
    for (const auto& l : lines) res.said += "\n  " + l;
    if (!res.empty.empty()) {
        std::string e;
        for (const auto& n : res.empty) e += (e.empty() ? "" : ", ") + n;
        res.said += "\n  " + tr("Nothing on: %1 (no slab made).", e);
    }
    for (const auto& n : rep.notes)
        if (n.find("could not") != std::string::npos) res.said += "\n  " + n;
    return res;
}

// ================================================================================================== 51B's entry point

std::vector<FloorArea> floorAreas(const Document& doc) { return floorAreas(doc, options::modelFilter(doc)); }

std::vector<FloorArea> floorAreas(const Document& doc, const std::function<bool(const Object&)>& counts)
{
    std::vector<FloorArea> out;
    std::map<std::string, std::pair<std::string, double>> levels;  // key -> name, elevation
    for (const Object& o : doc.objects())
        if (auto d = dataOf(o); d && d->kind == Kind::Level) levels[key(o.uuid)] = {o.name.empty() ? "Level " + std::to_string(o.id) : o.name, num(*d, "elevation", 0)};
    std::map<std::string, int> count;
    for (const Object& o : doc.objects()) {
        auto d = dataOf(o);
        if (!d || !isMassSlab(*d) || ON_Point::Cast(o.geometry.get())) continue;
        if (counts && !counts(o)) continue;  // card 51C: design options
        FloorArea f;
        f.slab = o.id;
        f.slabKey = key(o.uuid);
        f.level = str(*d, "level");
        if (auto it = levels.find(f.level); it != levels.end()) f.levelName = it->second.first, f.elevation = it->second.second;
        f.area = d->facts.num("cut_area", 0);
        f.lowArea = d->facts.num("low_area", 0);
        f.counted = d->facts.num("area", f.area - f.lowArea);
        f.perimeter = d->facts.num("perimeter", 0);
        ++count[f.level];
        out.push_back(f);
    }
    for (auto& f : out) f.pieces = count[f.level];
    std::stable_sort(out.begin(), out.end(), [](const FloorArea& a, const FloorArea& b) { return a.elevation < b.elevation; });
    return out;
}

// Card 59G: the levels 51A floors were cut on for one mass (its lasting id among the slab's masses).
std::vector<double> massFloorLevels(const Document& doc, const ON_UUID& mass)
{
    std::vector<double> out;
    const std::string k = key(mass);
    std::map<std::string, double> levels;
    for (const Object& o : doc.objects())
        if (auto d = dataOf(o); d && d->kind == Kind::Level) levels[key(o.uuid)] = num(*d, "elevation", 0);
    for (const Object& o : doc.objects()) {
        auto d = dataOf(o);
        if (!d || !isMassSlab(*d) || ON_Point::Cast(o.geometry.get())) continue;
        const json::Value* ms = d->params.get("masses");
        bool mine = false;
        if (ms && ms->isArray())
            for (const json::Value& v : ms->items) mine = mine || (v.isString() && v.s == k);
        if (!mine) continue;
        if (auto it = levels.find(str(*d, "level")); it != levels.end()) out.push_back(it->second);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

json::Value floorAreasJson(const Document& doc)
{
    const double M = metre(doc), m2 = M * M;
    json::Value v = json::Value::object();
    v.set("metre", json::Value::number(M));  // model units in a metre
    json::Value fl = json::Value::array();
    double total = 0, low = 0;
    for (const auto& f : floorAreas(doc)) {
        json::Value e = json::Value::object();
        e.set("slab", json::Value::number(double(f.slab)));
        e.set("level", json::Value::string(f.levelName));
        e.set("elevation", json::Value::number(f.elevation));
        e.set("area_m2", json::Value::number(f.counted / m2));
        e.set("low_area_m2", json::Value::number(f.lowArea / m2));
        e.set("cut_area_m2", json::Value::number(f.area / m2));
        e.set("perimeter", json::Value::number(f.perimeter));
        total += f.counted, low += f.lowArea;
        fl.push(std::move(e));
    }
    v.set("floors", std::move(fl));
    v.set("total_m2", json::Value::number(total / m2));
    v.set("low_total_m2", json::Value::number(low / m2));
    return v;
}

}  // namespace dn::arch::floors
