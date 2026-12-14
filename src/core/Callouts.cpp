// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/Callouts.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

#include "core/BrepWhere.h"
#include "core/Cage.h"
#include "core/Document.h"
#include "core/MeshSubDParts.h"
#include "core/Meshing.h"
#include "core/PartNames.h"
#include "core/SubD.h"
#include "core/SubDPicking.h"

namespace dn {

namespace {

json::Value pointJson(const ON_3dPoint& p)
{
    auto r = [](double v) { return json::Value::number(std::abs(v) < 1e-12 ? 0.0 : v); };
    return json::Value::array({r(p.x), r(p.y), r(p.z)});
}

std::optional<ON_3dPoint> pointFrom(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() < 2) return std::nullopt;
    for (const auto& i : v->items)
        if (!i.isNumber() || !std::isfinite(i.n)) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items.size() > 2 ? v->items[2].n : 0.0);
}

std::string lowerOf(std::string s)
{
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// The brep of a polysurface, surface or extrusion (held in `holder` when made); nullptr for others.
const ON_Brep* brepOf(const Object& o, std::unique_ptr<ON_Brep>& holder)
{
    if (!o.geometry) return nullptr;
    if (const auto* b = ON_Brep::Cast(o.geometry.get())) return b;
    if (const auto* e = ON_Extrusion::Cast(o.geometry.get())) {
        holder.reset(e->BrepForm());
        return holder.get();
    }
    if (const auto* s = ON_Surface::Cast(o.geometry.get())) {
        holder.reset(s->BrepForm());
        return holder.get();
    }
    return nullptr;
}

double signedVolume(const Polyhedron& p)
{
    double v = 0;
    for (const auto& f : p.faces)
        for (size_t k = 1; k + 1 < f.size(); ++k) {
            const ON_3dVector a(p.points[size_t(f[0])]), b(p.points[size_t(f[k])]), c(p.points[size_t(f[k + 1])]);
            v += a * ON_CrossProduct(b, c);
        }
    return v / 6.0;
}

void orientOutward(Polyhedron& p)
{
    if (signedVolume(p) < 0)
        for (auto& f : p.faces) std::reverse(f.begin(), f.end());
}

bool indicesOk(const Polyhedron& p)
{
    for (const auto& f : p.faces) {
        if (f.size() < 3) return false;
        for (int i : f)
            if (i < 0 || size_t(i) >= p.points.size()) return false;
    }
    return true;
}

// Segment a-b crosses triangle (p, q, r) inside both (not at the ends).
bool segmentHitsTriangle(const ON_3dPoint& a, const ON_3dPoint& b, const ON_3dPoint& p, const ON_3dPoint& q, const ON_3dPoint& r)
{
    const ON_3dVector d = b - a, e1 = q - p, e2 = r - p;
    const ON_3dVector h = ON_CrossProduct(d, e2);
    const double det = e1 * h;
    const double scale = std::max({e1.Length() * e2.Length(), d.Length() * e2.Length(), 1e-300});
    if (std::abs(det) < 1e-12 * scale) return false;
    const double inv = 1.0 / det;
    const ON_3dVector s = a - p;
    const double u = inv * (s * h);
    if (u <= 1e-9 || u >= 1 - 1e-9) return false;
    const ON_3dVector qv = ON_CrossProduct(s, e1);
    const double v = inv * (d * qv);
    if (v <= 1e-9 || u + v >= 1 - 1e-9) return false;
    const double t = inv * (e2 * qv);
    return t > 1e-9 && t < 1 - 1e-9;
}

}  // namespace

const char* calloutKindName(CalloutKind k)
{
    switch (k) {
    case CalloutKind::Keep: return "keep";
    case CalloutKind::Ask: return "ask";
    case CalloutKind::Change: break;
    }
    return "change";
}

const char* calloutScopeName(CalloutScope s)
{
    switch (s) {
    case CalloutScope::Faces: return "faces";
    case CalloutScope::Edges: return "edges";
    case CalloutScope::Vertices: return "vertices";
    case CalloutScope::Object: return "object";
    case CalloutScope::Region: return "region";
    case CalloutScope::None: break;
    }
    return "none";
}

std::optional<CalloutKind> calloutKindFrom(const std::string& name)
{
    const std::string n = lowerOf(name);
    if (n == "change") return CalloutKind::Change;
    if (n == "keep") return CalloutKind::Keep;
    if (n == "ask") return CalloutKind::Ask;
    return std::nullopt;
}

const Callout* CalloutSet::find(int number) const
{
    for (const Callout& c : items)
        if (c.number == number) return &c;
    return nullptr;
}

Callout* CalloutSet::find(int number)
{
    for (Callout& c : items)
        if (c.number == number) return &c;
    return nullptr;
}

int CalloutSet::takeNumber()
{
    int highest = 0;
    for (const Callout& c : items) highest = std::max(highest, c.number);
    nextNumber = highest + 2;
    return highest + 1;
}

int CalloutSet::openCount() const
{
    return int(std::count_if(items.begin(), items.end(), [](const Callout& c) { return !c.done; }));
}

// ---------------------------------------------------------------- regions

Polyhedron boxPolyhedron(const ON_Plane& plane, double x0, double x1, double y0, double y1, double z0, double z1)
{
    Polyhedron p;
    for (int iz = 0; iz < 2; ++iz)
        for (int iy = 0; iy < 2; ++iy)
            for (int ix = 0; ix < 2; ++ix)
                p.points.push_back(plane.PointAt(ix ? x1 : x0, iy ? y1 : y0) + plane.zaxis * (iz ? z1 : z0));
    p.faces = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {2, 0, 4, 6}, {1, 3, 7, 5}};
    orientOutward(p);
    return p;
}

Polyhedron prismPolyhedron(const ON_Plane& plane, const std::vector<ON_3dPoint>& outline, double height)
{
    Polyhedron p;
    std::vector<ON_3dPoint> ring;
    for (const ON_3dPoint& q : outline) {
        const ON_3dPoint on = plane.ClosestPointTo(q);
        if (!ring.empty() && on.DistanceTo(ring.back()) < 1e-9) continue;
        ring.push_back(on);
    }
    if (ring.size() > 2 && ring.front().DistanceTo(ring.back()) < 1e-9) ring.pop_back();
    if (ring.size() < 3 || std::abs(height) < 1e-12) return p;
    // Counterclockwise about the plane's normal.
    double area = 0;
    for (size_t i = 0; i < ring.size(); ++i) {
        double u0, v0, u1, v1;
        plane.ClosestPointTo(ring[i], &u0, &v0);
        plane.ClosestPointTo(ring[(i + 1) % ring.size()], &u1, &v1);
        area += u0 * v1 - u1 * v0;
    }
    if (area < 0) std::reverse(ring.begin(), ring.end());
    const int n = int(ring.size());
    for (const ON_3dPoint& q : ring) p.points.push_back(q);
    for (const ON_3dPoint& q : ring) p.points.push_back(q + plane.zaxis * height);
    std::vector<int> bottom, top;
    for (int i = n - 1; i >= 0; --i) bottom.push_back(i);
    for (int i = 0; i < n; ++i) top.push_back(n + i);
    p.faces.push_back(bottom);
    p.faces.push_back(top);
    for (int i = 0; i < n; ++i) p.faces.push_back({i, (i + 1) % n, n + (i + 1) % n, n + i});
    orientOutward(p);
    return p;
}

Polyhedron spherePolyhedron(const ON_3dPoint& centre, double radius)
{
    Polyhedron p;
    const int ringCount = 3, perRing = 8;
    p.points.push_back(centre - ON_3dVector(0, 0, radius));  // 0: bottom pole
    for (int r = 0; r < ringCount; ++r) {
        const double lat = -ON_PI / 2 + ON_PI * double(r + 1) / double(ringCount + 1);
        for (int k = 0; k < perRing; ++k) {
            const double lon = 2 * ON_PI * k / perRing;
            p.points.push_back(centre + ON_3dVector(radius * std::cos(lat) * std::cos(lon), radius * std::cos(lat) * std::sin(lon),
                                                    radius * std::sin(lat)));
        }
    }
    p.points.push_back(centre + ON_3dVector(0, 0, radius));  // last: top pole
    const int top = int(p.points.size()) - 1;
    auto at = [&](int r, int k) { return 1 + r * perRing + (k % perRing); };
    for (int k = 0; k < perRing; ++k) p.faces.push_back({0, at(0, k + 1), at(0, k)});
    for (int r = 0; r + 1 < ringCount; ++r)
        for (int k = 0; k < perRing; ++k) p.faces.push_back({at(r, k), at(r, k + 1), at(r + 1, k + 1), at(r + 1, k)});
    for (int k = 0; k < perRing; ++k) p.faces.push_back({top, at(ringCount - 1, k), at(ringCount - 1, k + 1)});
    orientOutward(p);
    return p;
}

Polyhedron polyhedronFromObject(const Object& o, int maxPoints)
{
    Polyhedron p;
    if (!o.geometry) return p;
    std::shared_ptr<const DisplayMesh> m = cachedMesh(o.geometry);
    if (!m || m->vertices.empty()) return p;
    // Weld equal points (a display mesh repeats them along face seams).
    std::vector<int> map(m->vertices.size());
    std::map<std::tuple<long long, long long, long long>, int> seen;
    ON_BoundingBox box;
    for (const auto& v : m->vertices) box.Set(v, box.IsValid());
    const double cell = std::max(box.Diagonal().Length() * 1e-6, 1e-9);
    for (size_t i = 0; i < m->vertices.size(); ++i) {
        const ON_3dPoint& v = m->vertices[i];
        const auto key = std::make_tuple(std::llround(v.x / cell), std::llround(v.y / cell), std::llround(v.z / cell));
        auto it = seen.find(key);
        if (it == seen.end()) {
            it = seen.emplace(key, int(p.points.size())).first;
            p.points.push_back(v);
        }
        map[i] = it->second;
    }
    if (int(p.points.size()) > maxPoints) return {};
    for (const auto& f : m->faces) {
        std::vector<int> face{map[size_t(f[0])], map[size_t(f[1])], map[size_t(f[2])]};
        if (f[3] != f[2]) face.push_back(map[size_t(f[3])]);
        std::vector<int> clean;
        for (int i : face)
            if (std::find(clean.begin(), clean.end(), i) == clean.end()) clean.push_back(i);
        if (clean.size() >= 3) p.faces.push_back(clean);
    }
    if (!polyhedronClosed(p)) return {};
    orientOutward(p);
    return p;
}

CalloutRegion cageRegion(const ON_Plane& plane, double x0, double x1, double y0, double y1, double z0, double z1, const int counts[3], int degree)
{
    CalloutRegion r;
    ON_BoundingBox box(ON_3dPoint(std::min(x0, x1), std::min(y0, y1), std::min(z0, z1)), ON_3dPoint(std::max(x0, x1), std::max(y0, y1), std::max(z0, z1)));
    CageOptions o;
    o.cplane = true;
    for (int d = 0; d < 3; ++d) {
        o.points[d] = std::clamp(counts[d], 2, 6);
        o.degree[d] = degree >= 3 ? 3 : 1;
    }
    const auto m = makeCage(box, plane, o);
    if (!m) return r;
    const ON_NurbsCage& c = m->m_nurbs_cage;
    r.shape = CalloutRegion::Shape::Cage;
    r.cageDegree = degree >= 3 ? 3 : 1;
    for (int d = 0; d < 3; ++d) r.cageCount[d] = c.CVCount(d);
    r.cagePlane = plane;
    for (int i = 0; i < c.CVCount(0); ++i)
        for (int j = 0; j < c.CVCount(1); ++j)
            for (int k = 0; k < c.CVCount(2); ++k) {
                ON_3dPoint p;
                c.GetCV(i, j, k, p);
                r.cagePoints.push_back(p);
            }
    return r;
}

bool cageOf(const CalloutRegion& r, ON_NurbsCage& c)
{
    if (r.shape != CalloutRegion::Shape::Cage) return false;
    int order[3];
    for (int d = 0; d < 3; ++d) {
        if (r.cageCount[d] < 2) return false;
        order[d] = std::clamp(r.cageDegree, 1, r.cageCount[d] - 1) + 1;
    }
    if (size_t(r.cageCount[0] * r.cageCount[1] * r.cageCount[2]) != r.cagePoints.size()) return false;
    if (!c.Create(3, false, order[0], order[1], order[2], r.cageCount[0], r.cageCount[1], r.cageCount[2])) return false;
    for (int dir = 0; dir < 3; ++dir) {
        const int spans = r.cageCount[dir] - order[dir] + 1;
        const int kc = order[dir] + r.cageCount[dir] - 2;
        for (int k = 0; k < kc; ++k) c.SetKnot(dir, k, double(std::clamp(k - (order[dir] - 2), 0, spans)) / spans);
    }
    size_t n = 0;
    for (int i = 0; i < r.cageCount[0]; ++i)
        for (int j = 0; j < r.cageCount[1]; ++j)
            for (int k = 0; k < r.cageCount[2]; ++k) c.SetCV(i, j, k, r.cagePoints[n++]);
    return true;
}

Polyhedron cageBoundary(const CalloutRegion& r, int n)
{
    Polyhedron p;
    ON_NurbsCage c;
    if (!cageOf(r, c)) return p;
    n = std::max(1, n);
    std::map<std::tuple<int, int, int>, int> index;  // the boundary points of the (n+1)^3 lattice, each once
    auto at = [&](int i, int j, int k) {
        const auto key = std::make_tuple(i, j, k);
        if (auto it = index.find(key); it != index.end()) return it->second;
        const int id = int(p.points.size());
        p.points.push_back(c.PointAt(double(i) / n, double(j) / n, double(k) / n));
        index.emplace(key, id);
        return id;
    };
    for (int a = 0; a < n; ++a)
        for (int b = 0; b < n; ++b) {
            p.faces.push_back({at(a, 0, b), at(a + 1, 0, b), at(a + 1, 0, b + 1), at(a, 0, b + 1)});
            p.faces.push_back({at(a, n, b), at(a, n, b + 1), at(a + 1, n, b + 1), at(a + 1, n, b)});
            p.faces.push_back({at(0, a, b), at(0, a, b + 1), at(0, a + 1, b + 1), at(0, a + 1, b)});
            p.faces.push_back({at(n, a, b), at(n, a + 1, b), at(n, a + 1, b + 1), at(n, a, b + 1)});
            p.faces.push_back({at(a, b, 0), at(a, b + 1, 0), at(a + 1, b + 1, 0), at(a + 1, b, 0)});
            p.faces.push_back({at(a, b, n), at(a + 1, b, n), at(a + 1, b + 1, n), at(a, b + 1, n)});
        }
    orientOutward(p);
    return p;
}

std::vector<std::pair<int, int>> cageLatticeLines(const CalloutRegion& r)
{
    std::vector<std::pair<int, int>> out;
    const int nx = r.cageCount[0], ny = r.cageCount[1], nz = r.cageCount[2];
    if (size_t(nx * ny * nz) != r.cagePoints.size()) return out;
    auto id = [&](int i, int j, int k) { return (i * ny + j) * nz + k; };
    for (int i = 0; i < nx; ++i)
        for (int j = 0; j < ny; ++j)
            for (int k = 0; k < nz; ++k) {
                if (i + 1 < nx) out.push_back({id(i, j, k), id(i + 1, j, k)});
                if (j + 1 < ny) out.push_back({id(i, j, k), id(i, j + 1, k)});
                if (k + 1 < nz) out.push_back({id(i, j, k), id(i, j, k + 1)});
            }
    return out;
}

std::optional<ON_3dPoint> cageParameters(const ON_NurbsCage& c, const ON_3dPoint& q)
{
    // A good start: the nearest of a 7 x 7 x 7 grid of the cage's points.
    const int g = 6;
    ON_3dPoint best(0.5, 0.5, 0.5);
    double bestD = 1e300;
    for (int i = 0; i <= g; ++i)
        for (int j = 0; j <= g; ++j)
            for (int k = 0; k <= g; ++k) {
                const ON_3dPoint uvw(double(i) / g, double(j) / g, double(k) / g);
                const double d = c.PointAt(uvw.x, uvw.y, uvw.z).DistanceTo(q);
                if (d < bestD) bestD = d, best = uvw;
            }
    const double tol = std::max(c.BoundingBox().Diagonal().Length(), 1e-9) * 1e-9;
    ON_3dPoint uvw = best;
    for (int it = 0; it < 40; ++it) {
        double v[12];
        if (!c.Evaluate(std::clamp(uvw.x, -0.5, 1.5), std::clamp(uvw.y, -0.5, 1.5), std::clamp(uvw.z, -0.5, 1.5), 1, 3, v)) return std::nullopt;
        const ON_3dVector f(v[0] - q.x, v[1] - q.y, v[2] - q.z);
        if (f.Length() <= tol) return uvw;
        const ON_3dVector du(v[3], v[4], v[5]), dv(v[6], v[7], v[8]), dw(v[9], v[10], v[11]);
        const double det = du * ON_CrossProduct(dv, dw);
        if (std::abs(det) < 1e-300) return std::nullopt;
        const double a = -(f * ON_CrossProduct(dv, dw)) / det;  // Cramer: J d = -f
        const double b = -(du * ON_CrossProduct(f, dw)) / det;
        const double e = -(du * ON_CrossProduct(dv, f)) / det;
        uvw += ON_3dVector(a, b, e);
        if (std::abs(a) + std::abs(b) + std::abs(e) < 1e-12) return uvw;
        if (std::abs(uvw.x) > 3 || std::abs(uvw.y) > 3 || std::abs(uvw.z) > 3) return std::nullopt;
    }
    return std::nullopt;
}

std::vector<std::pair<int, int>> polyhedronEdges(const Polyhedron& p)
{
    std::set<std::pair<int, int>> e;
    for (const auto& f : p.faces)
        for (size_t k = 0; k < f.size(); ++k) {
            const int a = f[k], b = f[(k + 1) % f.size()];
            e.insert({std::min(a, b), std::max(a, b)});
        }
    return {e.begin(), e.end()};
}

bool polyhedronClosed(const Polyhedron& p)
{
    if (p.points.size() < 4 || p.faces.size() < 4 || !indicesOk(p)) return false;
    std::map<std::pair<int, int>, int> directed;
    for (const auto& f : p.faces)
        for (size_t k = 0; k < f.size(); ++k) ++directed[{f[k], f[(k + 1) % f.size()]}];
    for (const auto& [e, n] : directed) {
        if (n != 1) return false;
        const auto back = directed.find({e.second, e.first});
        if (back == directed.end() || back->second != 1) return false;
    }
    return true;
}

bool polyhedronFolded(const Polyhedron& p)
{
    if (!indicesOk(p)) return true;
    struct Tri {
        int a, b, c, face;
    };
    std::vector<Tri> tris;
    for (size_t fi = 0; fi < p.faces.size(); ++fi) {
        const auto& f = p.faces[fi];
        for (size_t k = 1; k + 1 < f.size(); ++k) tris.push_back({f[0], f[k], f[k + 1], int(fi)});
    }
    auto shares = [](const Tri& s, const Tri& t) {
        for (int i : {s.a, s.b, s.c})
            if (i == t.a || i == t.b || i == t.c) return true;
        return false;
    };
    const auto& P = p.points;
    for (size_t i = 0; i < tris.size(); ++i)
        for (size_t j = i + 1; j < tris.size(); ++j) {
            const Tri &s = tris[i], &t = tris[j];
            if (s.face == t.face || shares(s, t)) continue;
            const ON_3dPoint sa = P[size_t(s.a)], sb = P[size_t(s.b)], sc = P[size_t(s.c)];
            const ON_3dPoint ta = P[size_t(t.a)], tb = P[size_t(t.b)], tc = P[size_t(t.c)];
            if (segmentHitsTriangle(sa, sb, ta, tb, tc) || segmentHitsTriangle(sb, sc, ta, tb, tc) || segmentHitsTriangle(sc, sa, ta, tb, tc) ||
                segmentHitsTriangle(ta, tb, sa, sb, sc) || segmentHitsTriangle(tb, tc, sa, sb, sc) || segmentHitsTriangle(tc, ta, sa, sb, sc))
                return true;
        }
    return false;
}

double polyhedronWinding(const Polyhedron& p, const ON_3dPoint& q)
{
    double total = 0;
    for (const auto& f : p.faces)
        for (size_t k = 1; k + 1 < f.size(); ++k) {
            const ON_3dVector a = p.points[size_t(f[0])] - q, b = p.points[size_t(f[k])] - q, c = p.points[size_t(f[k + 1])] - q;
            const double la = a.Length(), lb = b.Length(), lc = c.Length();
            if (la < 1e-300 || lb < 1e-300 || lc < 1e-300) return 0.5;  // on a corner
            const double num = a * ON_CrossProduct(b, c);
            const double den = la * lb * lc + (a * b) * lc + (a * c) * lb + (b * c) * la;
            total += 2.0 * std::atan2(num, den);
        }
    return total / (4.0 * ON_PI);
}

bool regionContains(const CalloutRegion& r, const ON_3dPoint& q)
{
    if (r.shape == CalloutRegion::Shape::Sphere) return q.DistanceTo(r.centre) <= r.radius;
    if (r.shape == CalloutRegion::Shape::Polyhedron) return std::abs(polyhedronWinding(r.poly, q)) > 0.5;
    if (r.shape == CalloutRegion::Shape::Cage) {
        ON_NurbsCage c;
        if (!cageOf(r, c)) return false;
        if (!regionBox(r).IsPointIn(q)) return false;  // a cage lies within its control points' box
        // Inside when q maps back into the parameter box; a cage folded so Newton does not settle: its boundary's winding.
        if (const auto uvw = cageParameters(c, q)) {
            const double e = 1e-9;
            return uvw->x >= -e && uvw->x <= 1 + e && uvw->y >= -e && uvw->y <= 1 + e && uvw->z >= -e && uvw->z <= 1 + e;
        }
        return std::abs(polyhedronWinding(cageBoundary(r, 8), q)) > 0.5;
    }
    return false;
}

ON_BoundingBox regionBox(const CalloutRegion& r)
{
    ON_BoundingBox b;
    if (r.shape == CalloutRegion::Shape::Sphere) {
        const ON_3dVector d(r.radius, r.radius, r.radius);
        b.Set(r.centre - d, false);
        b.Set(r.centre + d, true);
    } else if (r.shape == CalloutRegion::Shape::Polyhedron) {
        for (size_t i = 0; i < r.poly.points.size(); ++i) b.Set(r.poly.points[i], i > 0);
    } else if (r.shape == CalloutRegion::Shape::Cage) {
        for (size_t i = 0; i < r.cagePoints.size(); ++i) b.Set(r.cagePoints[i], i > 0);
    }
    return b;
}

ON_3dPoint polyhedronCentre(const Polyhedron& p)
{
    ON_3dVector s(0, 0, 0);
    for (const auto& q : p.points) s += ON_3dVector(q);
    return p.points.empty() ? ON_3dPoint::Origin : ON_3dPoint(s / double(p.points.size()));
}

bool polyhedronInsertPoint(Polyhedron& p, int i, int j, int* added)
{
    bool found = false;
    const int n = int(p.points.size());
    for (auto& f : p.faces)
        for (size_t k = 0; k < f.size(); ++k) {
            const int a = f[k], b = f[(k + 1) % f.size()];
            if ((a == i && b == j) || (a == j && b == i)) {
                f.insert(f.begin() + long(k) + 1, n);
                found = true;
                break;
            }
        }
    if (!found) return false;
    p.points.push_back(0.5 * (p.points[size_t(i)] + p.points[size_t(j)]));
    if (added) *added = n;
    return true;
}

bool polyhedronDeletePoint(Polyhedron& p, int k)
{
    if (k < 0 || size_t(k) >= p.points.size() || p.points.size() <= 4) return false;
    // Each face round k, as the path from the point after k to the one before it.
    std::vector<std::vector<int>> paths;
    std::vector<size_t> round;
    for (size_t fi = 0; fi < p.faces.size(); ++fi) {
        const auto& f = p.faces[fi];
        const auto it = std::find(f.begin(), f.end(), k);
        if (it == f.end()) continue;
        const size_t pos = size_t(it - f.begin());
        std::vector<int> path;
        for (size_t s = 1; s < f.size(); ++s) path.push_back(f[(pos + s) % f.size()]);
        paths.push_back(path);
        round.push_back(fi);
    }
    if (paths.size() < 2) return false;
    // Chained: each path ends where the next one starts.
    std::vector<int> loop = paths[0];
    std::vector<bool> used(paths.size(), false);
    used[0] = true;
    for (size_t step = 1; step < paths.size(); ++step) {
        bool linked = false;
        for (size_t q = 0; q < paths.size(); ++q)
            if (!used[q] && paths[q].front() == loop.back()) {
                loop.insert(loop.end(), paths[q].begin() + 1, paths[q].end());
                used[q] = linked = true;
                break;
            }
        if (!linked) return false;
    }
    if (loop.size() < 3 || loop.back() != loop.front()) return false;
    loop.pop_back();
    if (std::set<int>(loop.begin(), loop.end()).size() != loop.size()) return false;
    Polyhedron out;
    for (size_t fi = 0; fi < p.faces.size(); ++fi)
        if (std::find(round.begin(), round.end(), fi) == round.end()) out.faces.push_back(p.faces[fi]);
    out.faces.push_back(loop);
    for (size_t i = 0; i < p.points.size(); ++i)
        if (int(i) != k) out.points.push_back(p.points[i]);
    for (auto& f : out.faces)
        for (int& i : f)
            if (i > k) --i;
    if (!polyhedronClosed(out)) return false;
    p = std::move(out);
    return true;
}

// ---------------------------------------------------------------- JSON

json::Value regionToJson(const CalloutRegion& r)
{
    json::Value o = json::Value::object();
    if (r.shape == CalloutRegion::Shape::Sphere) {
        json::Value s = json::Value::object();
        s.set("centre", pointJson(r.centre));
        s.set("radius", json::Value::number(r.radius));
        o.set("sphere", s);
    } else if (r.shape == CalloutRegion::Shape::Polyhedron) {
        json::Value pts = json::Value::array(), faces = json::Value::array();
        for (const auto& q : r.poly.points) pts.push(pointJson(q));
        for (const auto& f : r.poly.faces) {
            json::Value fa = json::Value::array();
            for (int i : f) fa.push(json::Value::number(i));
            faces.push(fa);
        }
        json::Value s = json::Value::object();
        s.set("points", pts);
        s.set("faces", faces);
        o.set("polyhedron", s);
    } else if (r.shape == CalloutRegion::Shape::Cage) {
        json::Value s = json::Value::object();
        json::Value plane = json::Value::object();
        plane.set("origin", pointJson(r.cagePlane.origin));
        plane.set("x", pointJson(ON_3dPoint(r.cagePlane.xaxis)));
        plane.set("y", pointJson(ON_3dPoint(r.cagePlane.yaxis)));
        s.set("plane", plane);
        s.set("points", json::Value::array({json::Value::number(r.cageCount[0]), json::Value::number(r.cageCount[1]), json::Value::number(r.cageCount[2])}));
        s.set("degree", json::Value::number(r.cageDegree));
        json::Value cps = json::Value::array();
        for (const auto& q : r.cagePoints) cps.push(pointJson(q));
        s.set("control_points", cps);
        o.set("cage", s);
    }
    return o;
}

std::optional<CalloutRegion> regionFromJson(const std::string& key, const json::Value& v, std::string* why)
{
    auto fail = [&](const std::string& w) -> std::optional<CalloutRegion> {
        if (why) *why = w;
        return std::nullopt;
    };
    CalloutRegion r;
    if (!v.isObject()) return fail(key + " must be an object");
    if (key == "sphere") {
        const auto c = pointFrom(v.get("centre") ? v.get("centre") : v.get("center"));
        const double rad = v.num("radius", -1);
        if (!c) return fail("sphere needs \"centre\": [x, y, z]");
        if (!(rad > 0)) return fail("sphere needs \"radius\" more than 0");
        r.shape = CalloutRegion::Shape::Sphere;
        r.centre = *c;
        r.radius = rad;
        return r;
    }
    if (key == "box") {
        const auto lo = pointFrom(v.get("min")), hi = pointFrom(v.get("max"));
        if (!lo || !hi) return fail("box needs \"min\" and \"max\": [x, y, z] each");
        ON_Plane plane = ON_xy_plane;
        if (const json::Value* pl = v.get("plane"); pl && pl->isObject()) {
            const auto o = pointFrom(pl->get("origin")), x = pointFrom(pl->get("x")), y = pointFrom(pl->get("y"));
            if (!o || !x || !y) return fail("box plane needs \"origin\", \"x\" and \"y\" ([x, y, z] each; x and y directions)");
            plane = ON_Plane(*o, ON_3dVector(*x), ON_3dVector(*y));
            if (!plane.IsValid()) return fail("box plane's x and y directions must not be parallel");
        }
        const double x0 = std::min(lo->x, hi->x), x1 = std::max(lo->x, hi->x), y0 = std::min(lo->y, hi->y), y1 = std::max(lo->y, hi->y),
                     z0 = std::min(lo->z, hi->z), z1 = std::max(lo->z, hi->z);
        if (x1 - x0 <= 0 || y1 - y0 <= 0 || z1 - z0 <= 0) return fail("box must have a size in x, y and z");
        r.shape = CalloutRegion::Shape::Polyhedron;
        r.poly = boxPolyhedron(plane, x0, x1, y0, y1, z0, z1);
        return r;
    }
    if (key == "polyhedron") {
        const json::Value* pts = v.get("points");
        const json::Value* faces = v.get("faces");
        if (!pts || !pts->isArray() || !faces || !faces->isArray()) return fail("polyhedron needs \"points\" and \"faces\"");
        for (const auto& q : pts->items) {
            const auto p = pointFrom(&q);
            if (!p) return fail("each polyhedron point is [x, y, z]");
            r.poly.points.push_back(*p);
        }
        for (const auto& f : faces->items) {
            if (!f.isArray()) return fail("each polyhedron face is a list of point indices");
            std::vector<int> face;
            for (const auto& i : f.items) face.push_back(i.isNumber() ? int(i.n) : -1);
            r.poly.faces.push_back(face);
        }
        if (!indicesOk(r.poly)) return fail("a polyhedron face has fewer than 3 points or an index out of range");
        orientOutward(r.poly);
        if (!polyhedronClosed(r.poly))
            return fail("the polyhedron is not closed: every edge must be shared by two faces, the faces turned the same way");
        r.shape = CalloutRegion::Shape::Polyhedron;
        return r;
    }
    if (key == "cage") {
        ON_Plane plane = ON_xy_plane;
        if (const json::Value* pl = v.get("plane"); pl && pl->isObject()) {
            const auto o = pointFrom(pl->get("origin")), x = pointFrom(pl->get("x")), y = pointFrom(pl->get("y"));
            if (!o || !x || !y) return fail("cage plane needs \"origin\", \"x\" and \"y\" ([x, y, z] each)");
            plane = ON_Plane(*o, ON_3dVector(*x), ON_3dVector(*y));
            if (!plane.IsValid()) return fail("cage plane's x and y directions must not be parallel");
        }
        int counts[3] = {2, 2, 2};
        if (const json::Value* n = v.get("points"); n && n->isArray() && n->items.size() == 3)
            for (int d = 0; d < 3; ++d) counts[d] = int(n->items[size_t(d)].n);
        for (int d = 0; d < 3; ++d)
            if (counts[d] < 2 || counts[d] > 6) return fail("cage points are 2 to 6 in each direction");
        const int degree = int(v.num("degree", 1));
        if (degree != 1 && degree != 3) return fail("cage degree is 1 or 3");
        const json::Value* cps = v.get("control_points");
        ON_3dVector size(0, 0, 0);
        if (const auto sz = pointFrom(v.get("size"))) size = ON_3dVector(*sz);
        if (!cps && (size.x <= 0 || size.y <= 0 || size.z <= 0))
            return fail("cage needs \"size\": [dx, dy, dz] (more than 0 each) or \"control_points\"");
        r = cageRegion(plane, 0, size.x > 0 ? size.x : 1, 0, size.y > 0 ? size.y : 1, 0, size.z > 0 ? size.z : 1, counts, degree);
        if (r.shape != CalloutRegion::Shape::Cage) return fail("the cage could not be made");
        if (cps) {
            if (!cps->isArray() || cps->items.size() != r.cagePoints.size())
                return fail("cage control_points must list " + std::to_string(r.cagePoints.size()) +
                            " points, point (i, j, k) at index (i * ny + j) * nz + k");
            for (size_t i = 0; i < cps->items.size(); ++i) {
                const auto p = pointFrom(&cps->items[i]);
                if (!p) return fail("each cage control point is [x, y, z]");
                r.cagePoints[i] = *p;
            }
        }
        return r;
    }
    return fail("a region is sphere, box, cage or polyhedron");
}

json::Value calloutsToJson(const CalloutSet& set)
{
    json::Value root = json::Value::object();
    root.set("version", json::Value::number(1));
    root.set("next", json::Value::number(set.nextNumber));
    json::Value list = json::Value::array();
    for (const Callout& c : set.items) {
        json::Value o = json::Value::object();
        o.set("number", json::Value::number(c.number));
        o.set("kind", json::Value::string(calloutKindName(c.kind)));
        o.set("done", json::Value::boolean(c.done));
        o.set("text", json::Value::string(c.text));
        o.set("author", json::Value::string(c.author));
        o.set("anchor", pointJson(c.anchor));
        o.set("scope", json::Value::string(calloutScopeName(c.scope)));
        if (ON_UuidIsNotNil(c.objectUuid)) {
            ON_wString w;
            ON_UuidToString(c.objectUuid, w);
            o.set("object", json::Value::string(static_cast<const char*>(ON_String(w))));
        }
        if (!c.parts.empty()) {
            json::Value parts = json::Value::array();
            for (const CalloutPart& p : c.parts) {
                json::Value pj = json::Value::object();
                pj.set("index", json::Value::number(p.index));
                if (!p.where.isNull()) pj.set("where", p.where);
                if (!p.says.empty()) pj.set("says", json::Value::string(p.says));
                if (!p.name.empty()) pj.set("name", json::Value::string(p.name));
                parts.push(pj);
            }
            o.set("parts", parts);
        }
        if (c.region.shape != CalloutRegion::Shape::None) o.set("region", regionToJson(c.region));
        if (!c.replies.empty()) {
            json::Value rs = json::Value::array();
            for (const auto& r : c.replies) {
                json::Value rj = json::Value::object();
                rj.set("author", json::Value::string(r.author));
                rj.set("text", json::Value::string(r.text));
                rs.push(rj);
            }
            o.set("replies", rs);
        }
        if (c.bubbleDx != 0 || c.bubbleDy != 0)
            o.set("bubble", json::Value::array({json::Value::number(c.bubbleDx), json::Value::number(c.bubbleDy)}));
        if (c.eye.IsValid() && c.target.IsValid()) {
            o.set("eye", pointJson(c.eye));
            o.set("target", pointJson(c.target));
        }
        o.set("target_value", c.targetValue);
        list.push(o);
    }
    root.set("callouts", list);
    return root;
}

std::string calloutsText(const CalloutSet& set) { return json::write(calloutsToJson(set)); }

CalloutSet calloutsFromText(const std::string& text, const Document* doc)
{
    CalloutSet set;
    const auto root = json::parse(text);
    if (!root || !root->isObject()) return set;
    const json::Value* list = root->get("callouts");
    int highest = 0;
    if (list && list->isArray())
        for (const json::Value& o : list->items) {
            if (!o.isObject()) continue;
            Callout c;
            c.number = int(o.num("number", 0));
            if (c.number <= 0) continue;
            c.kind = calloutKindFrom(o.str("kind")).value_or(CalloutKind::Change);
            c.done = o.flag("done");
            c.text = o.str("text");
            c.author = o.str("author", "user");
            c.anchor = pointFrom(o.get("anchor")).value_or(ON_3dPoint::Origin);
            const std::string scope = o.str("scope");
            for (CalloutScope s : {CalloutScope::Faces, CalloutScope::Edges, CalloutScope::Vertices, CalloutScope::Object, CalloutScope::Region})
                if (scope == calloutScopeName(s)) c.scope = s;
            if (const std::string u = o.str("object"); !u.empty()) {
                c.objectUuid = ON_UuidFromString(u.c_str());
                if (doc)
                    if (const Object* obj = doc->findUuid(c.objectUuid)) c.object = obj->id;
            }
            if (const json::Value* parts = o.get("parts"); parts && parts->isArray())
                for (const auto& pj : parts->items) {
                    CalloutPart p;
                    p.index = int(pj.num("index", -1));
                    if (const json::Value* w = pj.get("where")) p.where = *w;
                    p.says = pj.str("says");
                    p.name = pj.str("name");
                    c.parts.push_back(p);
                }
            if (const json::Value* r = o.get("region"); r && r->isObject())
                for (const char* key : {"sphere", "polyhedron", "cage"})
                    if (const json::Value* v = r->get(key)) {
                        if (auto reg = regionFromJson(key, *v, nullptr)) c.region = *reg;
                        else if (std::string(key) == "polyhedron") {  // kept even when it folded or opened
                            CalloutRegion keep;
                            keep.shape = CalloutRegion::Shape::Polyhedron;
                            if (const json::Value* pts = v->get("points"); pts && pts->isArray())
                                for (const auto& q : pts->items)
                                    if (auto pt = pointFrom(&q)) keep.poly.points.push_back(*pt);
                            if (const json::Value* fs = v->get("faces"); fs && fs->isArray())
                                for (const auto& f : fs->items) {
                                    std::vector<int> face;
                                    for (const auto& i : f.items) face.push_back(int(i.n));
                                    keep.poly.faces.push_back(face);
                                }
                            if (indicesOk(keep.poly)) c.region = keep;
                        }
                    }
            if (const json::Value* rs = o.get("replies"); rs && rs->isArray())
                for (const auto& r : rs->items) c.replies.push_back({r.str("author", "user"), r.str("text")});
            if (const json::Value* b = o.get("bubble"); b && b->isArray() && b->items.size() == 2) {
                c.bubbleDx = b->items[0].n;
                c.bubbleDy = b->items[1].n;
            }
            c.eye = pointFrom(o.get("eye")).value_or(ON_3dPoint::UnsetPoint);
            c.target = pointFrom(o.get("target")).value_or(ON_3dPoint::UnsetPoint);
            if (const json::Value* t = o.get("target_value")) c.targetValue = *t;
            highest = std::max(highest, c.number);
            set.items.push_back(std::move(c));
        }
    set.nextNumber = highest + 1;  // card 39I2: one past the highest there (a stored "next" past deleted ones is not kept)
    return set;
}

// ---------------------------------------------------------------- scope and contents

namespace {

PartKind kindOfScope(CalloutScope s)
{
    return s == CalloutScope::Faces ? PartKind::Face : s == CalloutScope::Edges ? PartKind::Edge : PartKind::Vertex;
}

std::string pointWords(const ON_3dPoint& p)
{
    char buf[96];
    auto r = [](double v) { return std::abs(v) < 5e-7 ? 0.0 : v; };
    std::snprintf(buf, sizeof buf, "(%.4g, %.4g, %.4g)", r(p.x), r(p.y), r(p.z));
    return buf;
}

// A mesh's part numbered as list_faces ... number them (faces m_F, edges and vertices its topology's): its centre, and
// a face's normal (unit; zero for edges and vertices). False when there is no such part.
bool meshPartPlace(const ON_Mesh& m, PartKind k, int i, ON_3dPoint& centre, ON_3dVector& normal)
{
    normal = ON_3dVector::ZeroVector;
    if (i < 0) return false;
    if (k == PartKind::Face) {
        if (i >= m.m_F.Count()) return false;
        const ON_MeshFace& f = m.m_F[i];
        const int n = f.IsQuad() ? 4 : 3;
        ON_3dPoint c(0, 0, 0);
        for (int j = 0; j < n; ++j) c += ON_3dPoint(m.Vertex(f.vi[j]));
        centre = c / double(n);
        ON_3dVector nn(0, 0, 0);
        for (int j = 0; j < n; ++j) {
            const ON_3dPoint a = m.Vertex(f.vi[j]), b = m.Vertex(f.vi[(j + 1) % n]);
            nn.x += (a.y - b.y) * (a.z + b.z);
            nn.y += (a.z - b.z) * (a.x + b.x);
            nn.z += (a.x - b.x) * (a.y + b.y);
        }
        if (nn.Unitize()) normal = nn;
        return true;
    }
    const ON_MeshTopology& top = m.Topology();
    auto vertexAt = [&](int tv) { return ON_3dPoint(m.Vertex(top.m_topv[tv].m_vi[0])); };
    if (k == PartKind::Edge) {
        if (i >= top.m_tope.Count()) return false;
        centre = (vertexAt(top.m_tope[i].m_topvi[0]) + vertexAt(top.m_tope[i].m_topvi[1])) / 2;
        return true;
    }
    if (i >= top.m_topv.Count() || top.m_topv[i].m_v_count < 1) return false;
    centre = vertexAt(i);
    return true;
}

double meshSize(const ON_Mesh& m)
{
    const ON_BoundingBox b = m.BoundingBox();
    return b.IsValid() ? b.Diagonal().Length() : 0.0;
}

// The mesh part nearest where it was (`where`): its centre within 5 % of the mesh's size, a face facing within about
// 60 degrees of how it faced. -1 when none.
int meshFindAgain(const ON_Mesh& m, PartKind k, const json::Value& where, int was)
{
    const auto c = pointFrom(where.get("centre"));
    if (!c) return -1;
    const auto nv = pointFrom(where.get("normal"));
    const ON_3dVector n0 = nv ? ON_3dVector(*nv) : ON_3dVector::ZeroVector;
    const int count = k == PartKind::Face ? m.FaceCount() : k == PartKind::Edge ? m.Topology().m_tope.Count() : m.Topology().m_topv.Count();
    const double reach = std::max(meshSize(m) * 0.05, 1e-9);
    // As it was: found at once.
    ON_3dPoint at;
    ON_3dVector n;
    if (meshPartPlace(m, k, was, at, n) && at.DistanceTo(*c) <= reach * 1e-4 && (n0.IsZero() || n * n0 > 0.5)) return was;
    int best = -1;
    double bestD = reach;
    for (int i = 0; i < count; ++i) {
        if (!meshPartPlace(m, k, i, at, n)) continue;
        if (!n0.IsZero() && !n.IsZero() && n * n0 < 0.5) continue;
        const double d = at.DistanceTo(*c);
        if (d < bestD || (d == bestD && i == was)) bestD = d, best = i;
    }
    return best;
}

int subdIndexByName(const SubDNumbering& n, PartKind k, const std::string& name)
{
    const size_t at = name.find('@');
    if (at == std::string::npos) return -1;
    char* end = nullptr;
    const unsigned long id = std::strtoul(name.c_str() + at + 1, &end, 10);
    if (end == name.c_str() + at + 1) return -1;
    return n.indexOf({0, subdKindOf(k), unsigned(id)});
}

}  // namespace

CalloutPart calloutPartOf(const Document& doc, std::uint64_t object, CalloutScope scope, int index)
{
    CalloutPart p;
    p.index = index;
    const Object* o = doc.find(object);
    if (!o || (scope != CalloutScope::Faces && scope != CalloutScope::Edges && scope != CalloutScope::Vertices)) return p;
    const PartKind k = kindOfScope(scope);
    if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
        const SubDNumbering n = subdNumbering(*s);
        if (const unsigned id = n.idOf(k, index)) {
            p.name = subdPartName(subdKindOf(k), id);
            p.says = "SubD " + p.name;
        }
        return p;
    }
    if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
        ON_3dPoint c;
        ON_3dVector nrm;
        if (!meshPartPlace(*m, k, index, c, nrm)) return p;
        p.where = json::Value::object();
        p.where.set("centre", pointJson(c));
        if (!nrm.IsZero()) p.where.set("normal", pointJson(ON_3dPoint(nrm)));
        p.says = std::string("mesh ") + partWord(k) + " " + std::to_string(index) + (k == PartKind::Vertex ? " at " : " centred at ") + pointWords(c);
        return p;
    }
    if (scope == CalloutScope::Vertices) return p;
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(*o, holder);
    const bool faces = scope == CalloutScope::Faces;
    if (!b || index < 0 || index >= (faces ? b->m_F.Count() : b->m_E.Count())) return p;
    const FindAgain f = brepFindAgain(*b, faces, index, doc.absoluteTolerance());
    if (auto v = json::parse(f.where.json())) p.where = *v;
    p.says = f.says;
    return p;
}

int calloutPartIndexFromPick(const Document& doc, std::uint64_t object, CalloutScope scope, int part)
{
    const Object* o = doc.find(object);
    const auto* s = o ? ON_SubD::Cast(o->geometry.get()) : nullptr;
    if (!s || part < 0) return part;
    return subdNumbering(*s).indexOf({object, subdKindOf(kindOfScope(scope)), unsigned(part)});
}

int calloutNearestVertex(const Document& doc, std::uint64_t object, const ON_3dPoint& at)
{
    const Object* o = doc.find(object);
    if (!o || !o->geometry || !at.IsValid()) return -1;
    int index = -1;
    double best = 1e300;
    if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
        const SubDNumbering n = subdNumbering(*s);
        unsigned id = 0;
        for (const auto& [vid, p] : subdVertexPoints(doc, *o))
            if (const double d = p.DistanceTo(at); d < best) best = d, id = vid;
        return id ? n.indexOf({object, SubDPartVertex, id}) : -1;
    }
    if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
        const ON_MeshTopology& top = m->Topology();
        for (int i = 0; i < top.m_topv.Count(); ++i)
            if (top.m_topv[i].m_v_count > 0)
                if (const double d = ON_3dPoint(m->Vertex(top.m_topv[i].m_vi[0])).DistanceTo(at); d < best) best = d, index = i;
        return index;
    }
    std::unique_ptr<ON_Brep> holder;
    if (const ON_Brep* b = brepOf(*o, holder))
        for (int i = 0; i < b->m_V.Count(); ++i)
            if (const double d = b->m_V[i].point.DistanceTo(at); d < best) best = d, index = i;
    return index;
}

void calloutPartShape(const Document& doc, std::uint64_t object, CalloutScope scope, int index, CalloutPartShape& out)
{
    const Object* o = doc.find(object);
    if (!o || !o->geometry || index < 0) return;
    const PartKind k = kindOfScope(scope);
    if (const auto* s = ON_SubD::Cast(o->geometry.get())) {
        const SubDNumbering n = subdNumbering(*s);
        const unsigned id = n.idOf(k, index);
        if (!id) return;
        if (k == PartKind::Vertex) {
            for (const auto& [vid, p] : subdVertexPoints(doc, *o))
                if (vid == id) out.dots.push_back(p);
            return;
        }
        subdPartShape(o->geometry, {object, subdKindOf(k), id}, out.lines, out.dots);
        if (k == PartKind::Face)
            if (const auto shown = cachedSubDShown(o->geometry)) {
                const ON_Mesh& m = shown->mesh;
                for (int fi = 0; fi < m.m_F.Count() && size_t(fi) < shown->faceOwner.size(); ++fi) {
                    if (shown->faceOwner[size_t(fi)] != id) continue;
                    const ON_MeshFace& f = m.m_F[fi];
                    out.triangles.push_back({ON_3dPoint(m.m_V[f.vi[0]]), ON_3dPoint(m.m_V[f.vi[1]]), ON_3dPoint(m.m_V[f.vi[2]])});
                    if (f.IsQuad()) out.triangles.push_back({ON_3dPoint(m.m_V[f.vi[0]]), ON_3dPoint(m.m_V[f.vi[2]]), ON_3dPoint(m.m_V[f.vi[3]])});
                }
            }
        return;
    }
    if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
        if (k == PartKind::Face) {
            if (index >= m->m_F.Count()) return;
            const ON_MeshFace& f = m->m_F[index];
            std::vector<ON_3dPoint> loop;
            for (int j = 0; j < (f.IsQuad() ? 4 : 3); ++j) loop.push_back(m->Vertex(f.vi[j]));
            out.triangles.push_back({loop[0], loop[1], loop[2]});
            if (loop.size() == 4) out.triangles.push_back({loop[0], loop[2], loop[3]});
            loop.push_back(loop.front());
            out.lines.push_back(loop);
            return;
        }
        const ON_MeshTopology& top = m->Topology();
        auto vertexAt = [&](int tv) { return ON_3dPoint(m->Vertex(top.m_topv[tv].m_vi[0])); };
        if (k == PartKind::Edge && index < top.m_tope.Count())
            out.lines.push_back({vertexAt(top.m_tope[index].m_topvi[0]), vertexAt(top.m_tope[index].m_topvi[1])});
        else if (k == PartKind::Vertex && index < top.m_topv.Count() && top.m_topv[index].m_v_count > 0)
            out.dots.push_back(vertexAt(index));
        return;
    }
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(*o, holder);
    if (!b) return;
    auto edgeLine = [&](const ON_BrepEdge& e) {
        std::vector<ON_3dPoint> line;
        const int n = e.IsLinear() ? 1 : 32;
        for (int i = 0; i <= n; ++i) line.push_back(e.PointAt(e.Domain().ParameterAt(double(i) / n)));
        out.lines.push_back(std::move(line));
    };
    if (k == PartKind::Face && index < b->m_F.Count()) {
        const ON_BrepFace& f = b->m_F[index];
        for (int l = 0; l < f.LoopCount(); ++l)
            for (int t = 0; t < f.Loop(l)->TrimCount(); ++t)
                if (const ON_BrepEdge* e = f.Loop(l)->Trim(t)->Edge()) edgeLine(*e);
    } else if (k == PartKind::Edge && index < b->m_E.Count()) {
        edgeLine(b->m_E[index]);
    } else if (k == PartKind::Vertex && index < b->m_V.Count()) {
        out.dots.push_back(b->m_V[index].point);
    }
}

ON_3dPoint calloutPartPoint(const Document& doc, std::uint64_t object, CalloutScope scope, int index)
{
    const Object* o = doc.find(object);
    if (!o || !o->geometry || index < 0) return ON_3dPoint::UnsetPoint;
    const PartKind k = kindOfScope(scope);
    if (ON_SubD::Cast(o->geometry.get())) {
        // Where it shows: a face's patch point nearest its middle, an edge's middle sample, a vertex's shown point.
        CalloutPartShape s;
        calloutPartShape(doc, object, scope, index, s);
        if (k == PartKind::Vertex) return s.dots.empty() ? ON_3dPoint::UnsetPoint : s.dots.front();
        if (k == PartKind::Edge) {
            if (s.lines.empty() || s.lines.front().empty()) return ON_3dPoint::UnsetPoint;
            return s.lines.front()[s.lines.front().size() / 2];
        }
        if (s.triangles.empty()) return ON_3dPoint::UnsetPoint;
        ON_3dPoint c(0, 0, 0);
        for (const auto& t : s.triangles) c += (t[0] + t[1] + t[2]) / 3;
        c = c / double(s.triangles.size());
        ON_3dPoint best = s.triangles.front()[0];
        for (const auto& t : s.triangles) {
            const ON_3dPoint q = (t[0] + t[1] + t[2]) / 3;
            if (q.DistanceTo(c) < best.DistanceTo(c)) best = q;
        }
        return best;
    }
    if (const auto* m = ON_Mesh::Cast(o->geometry.get())) {
        ON_3dPoint c;
        ON_3dVector n;
        return meshPartPlace(*m, k, index, c, n) ? c : ON_3dPoint::UnsetPoint;
    }
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(*o, holder);
    if (!b) return ON_3dPoint::UnsetPoint;
    if (k == PartKind::Face && index < b->m_F.Count()) {
        const ON_BrepFace& f = b->m_F[index];
        const ON_BoundingBox pb = f.OuterLoop() ? f.OuterLoop()->m_pbox : ON_BoundingBox();
        return pb.IsValid() ? f.PointAt(0.5 * (pb.m_min.x + pb.m_max.x), 0.5 * (pb.m_min.y + pb.m_max.y)) : f.PointAt(f.Domain(0).Mid(), f.Domain(1).Mid());
    }
    if (k == PartKind::Edge && index < b->m_E.Count()) return b->m_E[index].PointAt(b->m_E[index].Domain().Mid());
    if (k == PartKind::Vertex && index < b->m_V.Count()) return b->m_V[index].point;
    return ON_3dPoint::UnsetPoint;
}

std::string calloutPartLabel(const Document& doc, std::uint64_t object, CalloutScope scope, int index)
{
    const PartKind k = kindOfScope(scope);
    const Object* o = doc.find(object);
    if (o)
        if (const auto* s = ON_SubD::Cast(o->geometry.get()))
            if (const unsigned id = subdNumbering(*s).idOf(k, index)) return subdPartName(subdKindOf(k), id);
    return std::string(o && ON_Mesh::Cast(o->geometry.get()) ? "mesh " : "") + partWord(k) + " " + std::to_string(index);
}

ResolvedScope resolveScope(const Document& doc, const Callout& c)
{
    ResolvedScope r;
    const Object* o = doc.find(c.object);
    r.objectThere = o != nullptr;
    if (!o || c.scope == CalloutScope::Object || c.scope == CalloutScope::Region || c.scope == CalloutScope::None) return r;
    const char* what = c.scope == CalloutScope::Faces ? "face" : c.scope == CalloutScope::Edges ? "edge" : "vertex";
    const PartKind kind = kindOfScope(c.scope);
    std::unique_ptr<ON_Brep> holder;
    const ON_Brep* b = brepOf(*o, holder);
    const auto* mesh = ON_Mesh::Cast(o->geometry.get());
    const auto* subd = ON_SubD::Cast(o->geometry.get());
    std::optional<SubDNumbering> numbering;  // made once (a SubD's parts by their lasting names)
    if (subd) numbering = subdNumbering(*subd);
    for (const CalloutPart& p : c.parts) {
        int now = -1;
        if (subd) {
            // By its lasting name (component id), which SubD edits keep; the index alone for an old callout.
            now = !p.name.empty() ? subdIndexByName(*numbering, kind, p.name)
                                  : (p.index >= 0 && p.index < numbering->count(kind) ? p.index : -1);
        } else if (mesh && !p.where.isNull()) {
            now = meshFindAgain(*mesh, kind, p.where, p.index);
        } else if (b && !p.where.isNull() && (c.scope == CalloutScope::Faces || c.scope == CalloutScope::Edges)) {
            std::string why;
            const auto found = brepPartsWhere(*b, c.scope == CalloutScope::Faces, p.where, doc.absoluteTolerance(), &why);
            if (found && !found->empty())
                now = std::find(found->begin(), found->end(), p.index) != found->end() ? p.index : found->front();
        } else {
            int count = 0;
            if (b) count = c.scope == CalloutScope::Faces ? b->m_F.Count() : c.scope == CalloutScope::Edges ? b->m_E.Count() : b->m_V.Count();
            else if (mesh) count = meshSubDPartCount(*mesh, kind);
            if (p.index >= 0 && p.index < count) now = p.index;
        }
        if (now < 0) {
            r.missing.push_back(std::string("the ") + what + " in the scope (" + (p.says.empty() ? what + std::string(" ") + std::to_string(p.index) : p.says) +
                                ") is no longer there");
            continue;
        }
        if (now != p.index) r.moved = true;
        if (std::find(r.indices.begin(), r.indices.end(), now) == r.indices.end()) {
            r.indices.push_back(now);
            if (subd) r.names.push_back(subdPartName(subdKindOf(kind), numbering->idOf(kind, now)));
        }
    }
    return r;
}

std::vector<RegionContent> regionContents(const Document& doc, const CalloutRegion& r)
{
    std::vector<RegionContent> out;
    const ON_BoundingBox rb = regionBox(r);
    if (!rb.IsValid()) return out;
    for (const Object& o : doc.objects()) {
        if (!o.geometry || !doc.isVisible(o)) continue;
        ON_BoundingBox ob;
        ON_BoundingBox both;
        if (!o.geometry->GetBoundingBox(ob) || !ob.IsValid() || !both.Intersection(rb, ob)) continue;
        RegionContent c;
        c.object = o.id;
        std::unique_ptr<ON_Brep> holder;
        auto test = [&](const ON_3dPoint& q) {
            ++c.pointsTested;
            const bool in = regionContains(r, q);
            if (in) ++c.pointsInside;
            return in;
        };
        if (const ON_Brep* b = brepOf(o, holder)) {
            for (int i = 0; i < b->m_F.Count(); ++i) {
                const ON_BrepFace& f = b->m_F[i];
                const ON_Interval u = f.Domain(0), v = f.Domain(1);
                ON_3dPoint mid = f.PointAt(u.Mid(), v.Mid());
                // A trimmed face's middle may lie off it: its outer loop's middle then.
                if (const ON_BrepLoop* loop = f.OuterLoop(); loop && loop->m_ti.Count() > 0) {
                    ON_BoundingBox pb = loop->m_pbox;
                    if (pb.IsValid()) mid = f.PointAt(0.5 * (pb.m_min.x + pb.m_max.x), 0.5 * (pb.m_min.y + pb.m_max.y));
                }
                if (test(mid)) c.faces.push_back(i);
            }
            for (int i = 0; i < b->m_E.Count(); ++i)
                if (test(b->m_E[i].PointAt(b->m_E[i].Domain().Mid()))) c.edges.push_back(i);
            for (int i = 0; i < b->m_V.Count(); ++i)
                if (test(b->m_V[i].point)) c.vertices.push_back(i);
        } else if (const auto* m = ON_Mesh::Cast(o.geometry.get())) {
            const int n = m->VertexCount();
            const int stride = std::max(1, n / 4000);
            for (int i = 0; i < n; i += stride)
                if (test(ON_3dPoint(m->m_V[i]))) c.vertices.push_back(i);
        } else if (const auto* crv = ON_Curve::Cast(o.geometry.get())) {
            const ON_Interval d = crv->Domain();
            for (int i = 0; i <= 32; ++i) test(crv->PointAt(d.ParameterAt(i / 32.0)));
        } else if (const auto* pt = ON_Point::Cast(o.geometry.get())) {
            test(pt->point);
        } else if (auto mesh = cachedMesh(o.geometry); mesh && !mesh->vertices.empty()) {
            const size_t n = mesh->vertices.size();
            const size_t stride = std::max<size_t>(1, n / 4000);
            for (size_t i = 0; i < n; i += stride) test(mesh->vertices[i]);
        } else {
            for (int i = 0; i < 8; ++i) test(ob.Corner(i & 1, (i >> 1) & 1, (i >> 2) & 1));
        }
        if (c.pointsInside == 0) continue;
        c.whole = c.pointsInside == c.pointsTested;
        out.push_back(std::move(c));
    }
    return out;
}

json::Value calloutInfo(const Document& doc, const Callout& c)
{
    json::Value o = json::Value::object();
    o.set("number", json::Value::number(c.number));
    o.set("kind", json::Value::string(calloutKindName(c.kind)));
    o.set("status", json::Value::string(c.done ? "done" : "open"));
    o.set("text", json::Value::string(c.text));
    o.set("author", json::Value::string(c.author));
    o.set("anchor", pointJson(c.anchor));
    json::Value scope = json::Value::object();
    std::string type = calloutScopeName(c.scope);
    if (c.scope == CalloutScope::Region)
        type = c.region.shape == CalloutRegion::Shape::Sphere ? "sphere" : c.region.shape == CalloutRegion::Shape::Cage ? "cage" : "polyhedron";
    scope.set("type", json::Value::string(type));
    std::vector<std::string> notes;
    if (c.scope != CalloutScope::Region && c.scope != CalloutScope::None) {
        scope.set("id", json::Value::number(double(c.object)));
        const ResolvedScope r = resolveScope(doc, c);
        if (!r.objectThere) notes.push_back("the object in the scope is no longer there");
        if (c.scope != CalloutScope::Object && r.objectThere) {
            json::Value idx = json::Value::array();
            for (int i : r.indices) idx.push(json::Value::number(i));
            scope.set(calloutScopeName(c.scope), idx);
            // Card CALL-SUBD: a SubD's parts by their lasting names too (face@12 ...: part= and select_parts take them).
            if (!r.names.empty()) {
                json::Value names = json::Value::array();
                for (const auto& n : r.names) names.push(json::Value::string(n));
                scope.set("names", names);
            }
            if (const Object* obj = doc.find(c.object))
                scope.set("object_kind", json::Value::string(ON_SubD::Cast(obj->geometry.get()) ? "subd" : ON_Mesh::Cast(obj->geometry.get()) ? "mesh" : "polysurface"));
            json::Value says = json::Value::array();
            for (const auto& p : c.parts)
                if (!p.says.empty()) says.push(json::Value::string(p.says));
            if (!says.items.empty()) scope.set("says", says);
            if (r.moved) notes.push_back("the model changed since: the parts were found again by what they are (indices now)");
            for (const auto& m : r.missing) notes.push_back(m);
        }
    }
    if (c.scope == CalloutScope::Region) {
        const json::Value reg = regionToJson(c.region);
        for (const auto& [k, v] : reg.fields) scope.set(k, v);
        if (c.region.shape == CalloutRegion::Shape::Polyhedron) {
            const bool closed = polyhedronClosed(c.region.poly), folded = closed && polyhedronFolded(c.region.poly);
            scope.set("valid", json::Value::boolean(closed && !folded));
            if (!closed) notes.push_back("the region is not closed");
            if (folded) notes.push_back("the region folds through itself (faces cross): what is inside may be wrong; move its points apart");
        } else if (c.region.shape == CalloutRegion::Shape::Cage) {
            const bool folded = polyhedronFolded(cageBoundary(c.region, 4));
            scope.set("valid", json::Value::boolean(!folded));
            if (folded) notes.push_back("the cage region folds through itself: what is inside may be wrong; move its points apart");
        }
        json::Value inside = json::Value::array();
        for (const RegionContent& rc : regionContents(doc, c.region)) {
            json::Value e = json::Value::object();
            e.set("id", json::Value::number(double(rc.object)));
            e.set("inside", json::Value::string(rc.whole ? "whole" : "part"));
            auto list = [&](const char* key, const std::vector<int>& v) {
                if (v.empty()) return;
                json::Value a = json::Value::array();
                for (size_t i = 0; i < v.size() && i < 200; ++i) a.push(json::Value::number(v[i]));
                e.set(key, a);
            };
            const Object* obj = doc.find(rc.object);
            const bool brep = obj && (ON_Brep::Cast(obj->geometry.get()) || ON_Extrusion::Cast(obj->geometry.get()) || ON_Surface::Cast(obj->geometry.get()));
            if (brep) {
                list("faces", rc.faces);
                list("edges", rc.edges);
                list("vertices", rc.vertices);
            } else {
                e.set("points_inside", json::Value::number(rc.pointsInside));
                e.set("points_tested", json::Value::number(rc.pointsTested));
            }
            inside.push(e);
        }
        o.set("inside_now", inside);
    }
    o.set("scope", scope);
    if (!notes.empty()) {
        json::Value n = json::Value::array();
        for (const auto& s : notes) n.push(json::Value::string(s));
        o.set("notes", n);
    }
    if (!c.replies.empty()) {
        json::Value rs = json::Value::array();
        for (const auto& r : c.replies) {
            json::Value rj = json::Value::object();
            rj.set("author", json::Value::string(r.author));
            rj.set("text", json::Value::string(r.text));
            rs.push(rj);
        }
        o.set("replies", rs);
    }
    if (c.eye.IsValid() && c.target.IsValid()) {
        json::Value cam = json::Value::object();
        cam.set("eye", pointJson(c.eye));
        cam.set("target", pointJson(c.target));
        o.set("camera", cam);
    }
    return o;
}

}  // namespace dn
