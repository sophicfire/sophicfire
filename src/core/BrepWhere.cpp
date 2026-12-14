// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 35L-B (docs/commands/ai_modeling_logic.md): a polysurface's faces and edges by a condition (see BrepWhere.h).
#include "core/BrepWhere.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>

#include "core/FilletDrag.h"
#include "core/SplitIso.h"
#include "core/SurfaceTools.h"

namespace dn {

namespace {

struct Part {
    std::string type;
    double radius = 0;
    ON_3dPoint mid = ON_3dPoint::UnsetPoint;
    ON_3dVector normal = ON_3dVector::ZeroVector;
    bool open = false;
    bool planar = false;  // a face lying in one plane
    ON_Plane plane;       // that plane
    std::vector<ON_3dPoint> samples;  // an edge's points along it
};

ON_3dVector unit(ON_3dVector v) { return v.Unitize() ? v : ON_3dVector::ZeroVector; }

double reachOf(const ON_Brep& b, double tol)
{
    const ON_BoundingBox box = b.BoundingBox();
    const double size = box.IsValid() ? box.Diagonal().Length() : 1;
    return std::max(tol, 1e-4 * size);
}

Part facePart(const ON_Brep& b, int i, double tol)
{
    Part p;
    const ON_BrepFace& f = b.m_F[i];
    const ON_Surface* s = f.SurfaceOf();
    p.mid = faceMiddlePoint(b, i);
    const ON_2dPoint uv = faceMiddleUv(b, i);
    p.normal = unit(outwardNormalAt(b, i, uv.x, uv.y));
    if (!s) return p.type = "freeform", p;
    ON_Plane pl;
    ON_Cylinder cyl;
    ON_Sphere sph;
    ON_Cone cone;
    ON_Torus tor;
    if (s->IsPlanar(&pl, tol)) {
        p.type = "plane";
        p.planar = true;
        p.plane = pl;
    } else if (s->IsCylinder(&cyl, tol)) {
        p.type = "cylinder";
        p.radius = cyl.circle.Radius();
    } else if (s->IsSphere(&sph, tol)) {
        p.type = "sphere";
        p.radius = sph.Radius();
    } else if (s->IsCone(&cone, tol)) {
        p.type = "cone";
        const ON_Line axis(cone.plane.origin, cone.plane.origin + cone.plane.zaxis);
        double t = 0;
        axis.ClosestPointTo(p.mid, &t);
        p.radius = axis.PointAt(t).DistanceTo(p.mid);
    } else if (s->IsTorus(&tor, tol)) {
        p.type = "torus";
        p.radius = tor.minor_radius;
    } else {
        p.type = "freeform";
    }
    return p;
}

Part edgePart(const ON_Brep& b, int i, double tol)
{
    Part p;
    const ON_BrepEdge& e = b.m_E[i];
    ON_Arc arc;
    if (e.IsLinear(tol)) p.type = "line";
    else if (e.IsArc(nullptr, &arc, tol)) {
        p.type = arc.IsCircle() ? "circle" : "arc";
        p.radius = arc.Radius();
    } else p.type = "curve";
    const ON_Interval d = e.Domain();
    for (int k = 0; k <= 6; ++k) p.samples.push_back(e.PointAt(d.ParameterAt(k / 6.0)));
    p.mid = e.PointAt(d.Mid());
    p.open = e.m_ti.Count() == 1;
    ON_3dVector sum = ON_3dVector::ZeroVector;
    for (int k = 0; k < e.m_ti.Count(); ++k) {
        const ON_BrepTrim& t = b.m_T[e.m_ti[k]];
        if (t.m_li < 0) continue;
        const int fi = b.m_L[t.m_li].m_fi;
        const ON_2dPoint uv = t.PointAt(t.Domain().Mid());
        sum += unit(outwardNormalAt(b, fi, uv.x, uv.y));
    }
    p.normal = unit(sum);
    return p;
}

std::optional<ON_3dPoint> point3(const json::Value* v)
{
    if (!v || !v->isArray() || v->items.size() != 3) return std::nullopt;
    for (const auto& c : v->items)
        if (!c.isNumber()) return std::nullopt;
    return ON_3dPoint(v->items[0].n, v->items[1].n, v->items[2].n);
}

// Card 39H3: where's plane: {"origin" (or "point"), "normal"}, or one of x, y, z: {"z": 30}.
// Card 39J3: a level on an axis: a number, or "max" / "min" (the polysurface's box there: {"z": "max"} is its top).
std::optional<double> levelOf(const json::Value& v, int ax, const ON_BoundingBox& box)
{
    if (v.isNumber()) return v.n;
    if (!v.isString() || !box.IsValid()) return std::nullopt;
    if (v.s == "max" || v.s == "top") return box.m_max[ax];
    if (v.s == "min" || v.s == "bottom") return box.m_min[ax];
    return std::nullopt;
}

std::optional<ON_Plane> planeOfWhere(const json::Value& v, const ON_BoundingBox& box)
{
    if (!v.isObject()) return std::nullopt;
    for (const char* axis : {"x", "y", "z"})
        if (const json::Value* a = v.get(axis)) {
            const auto level = levelOf(*a, axis[0] - 'x', box);
            if (!level || v.fields.size() > 1 + (v.get("tol") ? 1 : 0)) return std::nullopt;
            ON_3dPoint o(0, 0, 0);
            ON_3dVector n(0, 0, 0);
            o[axis[0] - 'x'] = *level;
            n[axis[0] - 'x'] = 1;
            return ON_Plane(o, n);
        }
    auto o = point3(v.get("origin"));
    if (!o) o = point3(v.get("point"));
    const auto n = point3(v.get("normal"));
    if (!o || !n) return std::nullopt;
    ON_3dVector d(n->x, n->y, n->z);
    if (!d.Unitize()) return std::nullopt;
    return ON_Plane(*o, d);
}

// Whether part p meets the condition; `why` set for a condition that cannot be read.
bool matches(const Part& p, const ON_BoundingBox& box, const json::Value& w, double tol, std::string& why)
{
    const ON_3dPoint centre = box.IsValid() ? box.Center() : ON_3dPoint::Origin;
    for (const auto& [k, v] : w.fields) {
        if (k == "tol" || k == "angle" || k == "within") continue;
        if (k == "near" || k == "face") continue;  // card 39J3: brepPartsWhere takes them (distances, the edges' faces)
        if (k == "type") {
            if (!v.isString()) return why = "type is a word (line, arc, circle, curve; plane, cylinder ...).", false;
            if (v.s != p.type && !(v.s == "arc" && p.type == "circle")) return false;
        } else if (k == "radius") {
            if (!v.isNumber()) return why = "radius is a number.", false;
            if (!(p.radius > 0) || std::fabs(p.radius - v.n) > std::max(tol, 1e-6 * v.n)) return false;
        } else if (k == "x" || k == "y" || k == "z") {
            const int ax = k == "x" ? 0 : k == "y" ? 1 : 2;
            const auto level = levelOf(v, ax, box);
            if (!level) return why = k + " is a number (the plane's place along that axis), or \"max\" / \"min\" (the solid's top / bottom there).", false;
            if (!p.samples.empty()) {
                for (const ON_3dPoint& q : p.samples)
                    if (std::fabs(q[ax] - *level) > tol) return false;
            } else {
                ON_3dVector a = ON_3dVector::ZeroVector;
                a[ax] = 1;
                if (!p.planar || std::fabs(std::fabs(unit(p.plane.zaxis) * a) - 1) > 1e-6 || std::fabs(p.mid[ax] - *level) > tol) return false;
            }
        } else if (k == "plane") {
            // Card 39H3: a plane in any direction ({"origin", "normal"}) or square to an axis ({"z": 30}).
            const auto pl = planeOfWhere(v, box);
            if (!pl) return why = "plane is {\"origin\": [x, y, z], \"normal\": [x, y, z]} or {\"z\": 30} (x, y or z; a number or \"max\" / \"min\").", false;
            if (!p.samples.empty()) {
                for (const ON_3dPoint& q : p.samples)
                    if (std::fabs(pl->DistanceTo(q)) > tol) return false;
            } else if (!p.planar || std::fabs(std::fabs(unit(p.plane.zaxis) * pl->zaxis) - 1) > 1e-6 || std::fabs(pl->DistanceTo(p.mid)) > tol) {
                return false;
            }
        } else if (k == "loop") {
            continue;  // card 39H3: brepPartsWhere takes it (it needs the edges' neighbours)
        } else if (k == "normal") {
            const auto n = point3(&v);
            ON_3dVector d = n ? ON_3dVector(n->x, n->y, n->z) : ON_3dVector::ZeroVector;
            if (!d.Unitize()) return why = "normal is a direction [x, y, z], not all 0.", false;
            const double angle = std::clamp(w.num("angle", 30), 0.0, 180.0);
            if (!(p.normal * d >= std::cos(angle * ON_PI / 180) - 1e-9)) return false;
        } else if (k == "box") {
            const auto lo = v.isObject() ? point3(v.get("min")) : std::nullopt, hi = v.isObject() ? point3(v.get("max")) : std::nullopt;
            if (!lo || !hi) return why = "box is {\"min\": [x, y, z], \"max\": [x, y, z]}.", false;
            for (int a = 0; a < 3; ++a)
                if (p.mid[a] < (*lo)[a] - tol || p.mid[a] > (*hi)[a] + tol) return false;
        } else if (k == "side") {
            if (!v.isString() || v.s.size() != 2 || (v.s[0] != '+' && v.s[0] != '-') || v.s[1] < 'x' || v.s[1] > 'z')
                return why = "side is +x, -x, +y, -y, +z or -z.", false;
            const int ax = v.s[1] - 'x';
            const double d = p.mid[ax] - centre[ax];
            if (v.s[0] == '+' ? d <= tol : d >= -tol) return false;
        } else if (k == "open") {
            if (!v.isBool()) return why = "open is true or false.", false;
            if (p.samples.empty() || p.open != v.b) return false;
        } else {
            std::string keys;
            for (const std::string& n : brepWhereKeys()) keys += (keys.empty() ? "" : ", ") + n;
            return why = "a polysurface's where does not know '" + k + "' (it takes " + keys + ").", false;
        }
    }
    return true;
}

std::string num(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.6g", std::fabs(v) < 1e-9 ? 0.0 : v);
    return b;
}

Info toInfo(const json::Value& v)
{
    switch (v.kind) {
    case json::Value::Kind::Bool: return Info::of(v.b);
    case json::Value::Kind::Number: return Info::of(v.n);
    case json::Value::Kind::String: return Info::of(v.s);
    case json::Value::Kind::Array: {
        std::vector<Info> l;
        for (const auto& i : v.items) l.push_back(toInfo(i));
        return Info::listOf(std::move(l));
    }
    case json::Value::Kind::Object: {
        Info m = Info::mapOf();
        for (const auto& [k, x] : v.fields) m.set(k, toInfo(x));
        return m;
    }
    default: return {};
    }
}

json::Value pointJson(const ON_3dPoint& p)
{
    return json::Value::array({json::Value::number(std::stod(num(p.x))), json::Value::number(std::stod(num(p.y))), json::Value::number(std::stod(num(p.z)))});
}

}  // namespace

const std::vector<std::string>& brepWhereKeys()
{
    static const std::vector<std::string> k = {"type", "radius", "x", "y", "z", "plane", "normal", "angle", "box", "side", "open", "loop",
                                               "face", "near", "within", "tol"};
    return k;
}

namespace {

struct Indexed {
    std::vector<Part> parts;
    ON_BoundingBox box;
    double t = 0;
};

Indexed indexed(const ON_Brep& b, bool faces, double t)
{
    Indexed x;
    x.t = t;
    x.box = b.BoundingBox();
    const int n = faces ? b.m_F.Count() : b.m_E.Count();
    for (int i = 0; i < n; ++i) x.parts.push_back(faces ? facePart(b, i, t) : edgePart(b, i, t));
    return x;
}

std::optional<std::vector<int>> pick(const Indexed& x, const json::Value& where, std::string* why)
{
    if (!where.isObject()) {
        if (why) *why = "where is a condition: an object such as {\"type\": \"circle\", \"radius\": 40, \"z\": 120}.";
        return std::nullopt;
    }
    const double t = where.get("tol") && where.get("tol")->isNumber() ? where.get("tol")->n : x.t;
    std::vector<int> out;
    for (size_t i = 0; i < x.parts.size(); ++i) {
        std::string w;
        const bool ok = matches(x.parts[i], x.box, where, t, w);
        if (!w.empty()) {
            if (why) *why = w;
            return std::nullopt;
        }
        if (ok) out.push_back(int(i));
    }
    return out;
}

}  // namespace

namespace {

// How far p is from edge e: the nearest of 64 points along it, then narrowed down round that one.
double edgeDistance(const ON_Brep& b, int e, const ON_3dPoint& p)
{
    const ON_BrepEdge& edge = b.m_E[e];
    const ON_Interval d = edge.Domain();
    constexpr int kN = 64;
    double bestT = d.Min(), best = ON_DBL_MAX;
    for (int k = 0; k <= kN; ++k) {
        const double t = d.ParameterAt(double(k) / kN), dist = edge.PointAt(t).DistanceTo(p);
        if (dist < best) best = dist, bestT = t;
    }
    double lo = std::max(d.Min(), bestT - d.Length() / kN), hi = std::min(d.Max(), bestT + d.Length() / kN);
    for (int it = 0; it < 40; ++it) {
        const double a = lo + (hi - lo) / 3, c = hi - (hi - lo) / 3;
        if (edge.PointAt(a).DistanceTo(p) < edge.PointAt(c).DistanceTo(p)) hi = c;
        else lo = a;
    }
    return std::min(best, edge.PointAt(0.5 * (lo + hi)).DistanceTo(p));
}

// How far p is from face f (inside its trims; else from its nearest edge).
double faceDistance(const ON_Brep& b, int f, const ON_3dPoint& p)
{
    const ON_BrepFace& face = b.m_F[f];
    double best = ON_DBL_MAX;
    if (const ON_Surface* s = face.SurfaceOf()) {
        double u = 0, v = 0;
        const double d = nearestOnSurface(*s, p, u, v);
        if (insideTrims(face, u, v)) return d;
    }
    // Outside its trims: the nearest of its edges.
    for (int li = 0; li < face.LoopCount(); ++li)
        for (int ti = 0; face.Loop(li) && ti < face.Loop(li)->TrimCount(); ++ti) {
            const ON_BrepTrim* t = face.Loop(li)->Trim(ti);
            if (!t || t->m_ei < 0) continue;
            best = std::min(best, edgeDistance(b, t->m_ei, p));
        }
    return best;
}

}  // namespace

std::optional<std::vector<int>> brepPartsWhere(const ON_Brep& b, bool faces, const json::Value& where, double tol, std::string* why)
{
    if (!where.isObject()) return pick(Indexed{}, where, why);
    auto bad = [&](const std::string& w) -> std::optional<std::vector<int>> {
        if (why) *why = w;
        return std::nullopt;
    };
    const json::Value* loop = where.get("loop");
    const json::Value* faceCond = where.get("face");
    const json::Value* nearV = where.get("near");
    const json::Value* withinV = where.get("within");
    if (loop && faces)
        return bad("loop picks edges (a face's boundary loop through an edge, or a tangent chain): list_edges, or select_parts with kind=edges.");
    // Card 39J3: face= picks edges by their faces ({"face": {"normal": [0, 0, 1]}}: the edges of the faces facing up).
    if (faceCond && faces) return bad("face= inside where picks edges by their faces; for faces give the face's own condition.");
    if (faceCond && !faceCond->isObject())
        return bad("where's face is a face's condition: {\"face\": {\"normal\": [0, 0, 1]}} (the edges of the faces facing up), {\"face\": {\"z\": \"max\"}}.");
    std::optional<ON_3dPoint> nearP;
    if (nearV) {
        nearP = point3(nearV);
        if (!nearP) return bad("near is a point [x, y, z]: the part nearest it (with within=d: every part within d of it).");
    }
    if (withinV && (!nearV || !withinV->isNumber() || withinV->n < 0))
        return bad("within goes with near: {\"near\": [x, y, z], \"within\": 5} (every part within 5 of the point).");
    json::Value rest = json::Value::object();
    for (const auto& [k, v] : where.fields)
        if (k != "loop" && k != "face" && k != "near" && k != "within") rest.set(k, v);
    auto out = pick(indexed(b, faces, reachOf(b, tol)), rest, why);
    if (!out) return std::nullopt;
    auto keep = [&](const std::vector<int>& allowed) {
        std::vector<int> kept;
        for (int e : *out)
            if (std::binary_search(allowed.begin(), allowed.end(), e)) kept.push_back(e);
        *out = std::move(kept);
    };
    if (loop) {
        // Card 39H3: the edges in a loop with an edge, and of them those meeting the other keys.
        const auto ring = brepLoopEdges(b, *loop, why);
        if (!ring) return std::nullopt;
        keep(*ring);
    }
    if (faceCond) {
        const auto fs = brepPartsWhere(b, true, *faceCond, tol, why);
        if (!fs) return std::nullopt;
        std::vector<int> edges;
        for (int f : *fs)
            for (int li = 0; li < b.m_F[f].LoopCount(); ++li)
                for (int ti = 0; b.m_F[f].Loop(li) && ti < b.m_F[f].Loop(li)->TrimCount(); ++ti)
                    if (const ON_BrepTrim* t = b.m_F[f].Loop(li)->Trim(ti); t && t->m_ei >= 0) edges.push_back(t->m_ei);
        std::sort(edges.begin(), edges.end());
        edges.erase(std::unique(edges.begin(), edges.end()), edges.end());
        keep(edges);
    }
    if (nearP && !out->empty()) {
        // The nearest (and those as near, within the tolerance), or every one within `within`.
        const double t = where.get("tol") && where.get("tol")->isNumber() ? where.get("tol")->n : reachOf(b, tol);
        std::vector<std::pair<double, int>> d;
        for (int i : *out) d.push_back({faces ? faceDistance(b, i, *nearP) : edgeDistance(b, i, *nearP), i});
        double reach = withinV ? withinV->n + t : ON_DBL_MAX;
        if (!withinV) {
            double nearest = ON_DBL_MAX;
            for (const auto& [dist, i] : d) nearest = std::min(nearest, dist);
            reach = nearest + t;
        }
        out->clear();
        for (const auto& [dist, i] : d)
            if (dist <= reach) out->push_back(i);
    }
    return out;
}

std::optional<std::vector<int>> brepLoopEdges(const ON_Brep& b, const json::Value& loop, std::string* why, std::string* says)
{
    auto bad = [&](const std::string& w) -> std::optional<std::vector<int>> {
        if (why) *why = w;
        return std::nullopt;
    };
    const std::string form = "loop is an edge index (list_edges), {\"edge\": e, \"face\": f} (face f's boundary loop through edge e) or "
                             "{\"edge\": e, \"tangent\": true} (e and the edges tangent to it end to end).";
    const json::Value* ev = loop.isNumber() ? &loop : loop.get("edge");
    if (!ev || !ev->isNumber()) return bad(form);
    for (const auto& [k, v] : loop.fields)
        if (k != "edge" && k != "face" && k != "tangent") return bad("loop does not know '" + k + "'. " + form);
    const int e = int(ev->n);
    if (e < 0 || e >= b.m_E.Count() || double(e) != ev->n)
        return bad("loop: edge " + num(ev->n) + " is not one of this polysurface's edges (0-" + std::to_string(b.m_E.Count() - 1) + ", list_edges).");
    const json::Value* tv = loop.get("tangent");
    if (tv && !tv->isBool()) return bad("loop's tangent is true or false.");
    const json::Value* fv = loop.get("face");
    if (tv && tv->b) {
        if (fv) return bad("loop takes face or tangent, not both.");
        std::vector<int> chain = tangentEdgeChain(b, e);
        if (chain.empty()) chain.push_back(e);
        std::sort(chain.begin(), chain.end());
        chain.erase(std::unique(chain.begin(), chain.end()), chain.end());
        if (says) *says = "the tangent chain through edge " + std::to_string(e) + " (" + std::to_string(chain.size()) + (chain.size() == 1 ? " edge)" : " edges)");
        return chain;
    }
    // The faces on the edge's sides, each with the loop through the edge.
    const ON_BrepEdge& edge = b.m_E[e];
    std::vector<std::pair<int, int>> sides;  // face, loop
    for (int k = 0; k < edge.m_ti.Count(); ++k) {
        const int ti = edge.m_ti[k];
        if (ti < 0 || ti >= b.m_T.Count()) continue;
        const int li = b.m_T[ti].m_li;
        if (li < 0 || li >= b.m_L.Count()) continue;
        const int fi = b.m_L[li].m_fi;
        if (std::none_of(sides.begin(), sides.end(), [&](const auto& s) { return s.first == fi; })) sides.push_back({fi, li});
    }
    if (sides.empty()) return bad("loop: edge " + std::to_string(e) + " has no face.");
    std::string faceList;
    for (const auto& s : sides) faceList += (faceList.empty() ? "" : ", ") + std::to_string(s.first);
    size_t chosen = 0;
    if (fv) {
        if (!fv->isNumber()) return bad(form);
        const auto it = std::find_if(sides.begin(), sides.end(), [&](const auto& s) { return double(s.first) == fv->n; });
        if (it == sides.end()) return bad("loop: edge " + std::to_string(e) + " is not on face " + num(fv->n) + " (its faces: " + faceList + ").");
        chosen = size_t(it - sides.begin());
    } else if (sides.size() > 1) {
        // The planar face; of two, the more level one (a top or a floor: levels read best); else the first.
        const double t = reachOf(b, 0);
        double best = -1;
        for (size_t i = 0; i < sides.size(); ++i) {
            const Part p = facePart(b, sides[i].first, t);
            const double score = p.planar ? 1 + std::fabs(unit(p.plane.zaxis).z) : 0;
            if (score > best + 1e-9) best = score, chosen = i;
        }
    }
    const ON_BrepLoop& l = b.m_L[sides[chosen].second];
    std::vector<int> out;
    for (int k = 0; k < l.m_ti.Count(); ++k) {
        const int ti = l.m_ti[k];
        if (ti >= 0 && ti < b.m_T.Count() && b.m_T[ti].m_ei >= 0) out.push_back(b.m_T[ti].m_ei);
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    if (says) {
        const int f = sides[chosen].first;
        *says = std::string(l.m_type == ON_BrepLoop::inner ? "the inner boundary loop (a hole's rim) of face " : "the boundary loop of face ") +
                std::to_string(f) + " through edge " + std::to_string(e) + " (" + std::to_string(out.size()) + (out.size() == 1 ? " edge)" : " edges)");
        for (const auto& s : sides)
            if (s.first != f)
                *says += "; edge " + std::to_string(e) + "'s other face is " + std::to_string(s.first) + ": {\"edge\": " + std::to_string(e) +
                         ", \"face\": " + std::to_string(s.first) + "} for its loop";
    }
    return out;
}

FindAgain brepFindAgain(const ON_Brep& b, bool face, int index, double tol)
{
    const auto x = std::make_shared<Indexed>(indexed(b, face, reachOf(b, tol)));
    return brepFindAgain(b, face, index, x);
}

FindAgain brepFindAgain(const ON_Brep& b, bool face, int index, const std::shared_ptr<const void>& cache)
{
    FindAgain r;
    const Indexed& x = *static_cast<const Indexed*>(cache.get());
    const double t = x.t;
    if (index < 0 || size_t(index) >= x.parts.size()) return r;
    const Part& p = x.parts[size_t(index)];
    json::Value w = json::Value::object();
    std::vector<std::string> words;
    static const std::map<std::string, std::string> edgeWord = {{"line", "straight edge"}, {"arc", "arc edge"}, {"circle", "circular edge"}, {"curve", "curved edge"}};
    static const std::map<std::string, std::string> faceWord = {{"plane", "planar face"}, {"cylinder", "cylindrical face"}, {"cone", "conical face"},
                                                                {"sphere", "spherical face"}, {"torus", "toroidal face"}, {"freeform", "free-form face"}};
    w.set("type", json::Value::string(p.type));
    words.push_back(face ? faceWord.at(p.type) : edgeWord.at(p.type));
    if (p.radius > 0) {
        w.set("radius", json::Value::number(std::stod(num(p.radius))));
        words.push_back("radius " + num(p.radius));
    }
    auto count = [&]() {
        const auto got = pick(x, w, nullptr);
        return got ? got->size() : size_t(0);
    };
    if (!face && p.open) {
        w.set("open", json::Value::boolean(true));
        words.push_back("open");
    }
    // On a plane square to an axis (z first: levels read best).
    for (int ax : {2, 0, 1}) {
        if (count() <= 1) break;
        const char* key = ax == 0 ? "x" : ax == 1 ? "y" : "z";
        bool on = true;
        if (!p.samples.empty()) {
            for (const ON_3dPoint& q : p.samples) on = on && std::fabs(q[ax] - p.mid[ax]) <= t;
        } else {
            ON_3dVector a = ON_3dVector::ZeroVector;
            a[ax] = 1;
            on = p.planar && std::fabs(std::fabs(unit(p.plane.zaxis) * a) - 1) <= 1e-6;
        }
        if (!on) continue;
        w.set(key, json::Value::number(std::stod(num(p.mid[ax]))));
        words.push_back(std::string("at ") + key + " " + num(p.mid[ax]));
    }
    if (face && count() > 1 && !p.normal.IsZero()) {
        w.set("normal", pointJson(ON_3dPoint(p.normal.x, p.normal.y, p.normal.z)));
        w.set("angle", json::Value::number(5));
        words.push_back("facing " + num(p.normal.x) + "," + num(p.normal.y) + "," + num(p.normal.z));
    }
    if (count() > 1) {
        const double h = std::max(10 * t, 1e-3 * (b.BoundingBox().IsValid() ? b.BoundingBox().Diagonal().Length() : 1));
        json::Value box = json::Value::object();
        box.set("min", pointJson(p.mid - ON_3dVector(h, h, h)));
        box.set("max", pointJson(p.mid + ON_3dVector(h, h, h)));
        w.set("box", box);
        words.push_back("middle near " + num(p.mid.x) + "," + num(p.mid.y) + "," + num(p.mid.z));
    }
    r.unique = count() == 1;
    r.where = toInfo(w);
    for (size_t i = 0; i < words.size(); ++i) r.says += (i ? ", " : "") + words[i];
    return r;
}

}  // namespace dn

namespace dn {

std::shared_ptr<const void> brepWhereCache(const ON_Brep& b, bool faces, double tol)
{
    return std::make_shared<Indexed>(indexed(b, faces, reachOf(b, tol)));
}

}  // namespace dn
