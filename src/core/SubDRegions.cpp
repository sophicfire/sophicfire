// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
// Card 34C (docs/commands/ai_freeform.md): SubD and mesh parts by condition, named face groups, a net's quality. See
// SubDRegions.h.
#include "core/SubDRegions.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <set>

#include "core/CageTopology.h"
#include "core/SubD.h"
#include "core/SurfaceQuality.h"

namespace dn {

// ---- topology ------------------------------------------------------------------------------------------------------

int PartTopo::count(PartKind k) const
{
    return k == PartKind::Face ? int(faces.size()) : k == PartKind::Edge ? int(edges.size()) : int(pts.size());
}

ON_3dPoint PartTopo::centre(PartKind k, int i) const
{
    if (k == PartKind::Face) return faceCentre[size_t(i)];
    if (k == PartKind::Edge) return (pts[size_t(edges[size_t(i)].first)] + pts[size_t(edges[size_t(i)].second)]) / 2;
    return pts[size_t(i)];
}

ON_3dVector PartTopo::normal(PartKind k, int i) const
{
    if (k == PartKind::Face) return faceNormal[size_t(i)];
    ON_3dVector n(0, 0, 0);
    for (int f : k == PartKind::Edge ? edgeFaces[size_t(i)] : vertexFaces[size_t(i)]) n += faceNormal[size_t(f)];
    n.Unitize();
    return n;
}

int PartTopo::edgeOf(int a, int b) const
{
    if (a < 0 || size_t(a) >= vertexEdges.size()) return -1;
    for (int e : vertexEdges[size_t(a)])
        if ((edges[size_t(e)].first == b) || (edges[size_t(e)].second == b)) return e;
    return -1;
}

bool PartTopo::inGroup(int face, const std::string& name) const
{
    if (face < 0 || size_t(face) >= faceNames.size()) return false;
    for (const std::string& n : faceNames[size_t(face)])
        if (n == name) return true;
    return false;
}

namespace {

std::string lower(std::string t)
{
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return t;
}

ON_3dVector newell(const std::vector<ON_3dPoint>& pts, const std::vector<int>& F)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < F.size(); ++i) {
        const ON_3dPoint& a = pts[size_t(F[i])];
        const ON_3dPoint& b = pts[size_t(F[(i + 1) % F.size()])];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    n.Unitize();
    return n;
}

void finish(PartTopo& p)
{
    p.vertexEdges.assign(p.pts.size(), {});
    p.vertexFaces.assign(p.pts.size(), {});
    for (size_t e = 0; e < p.edges.size(); ++e) {
        p.vertexEdges[size_t(p.edges[e].first)].push_back(int(e));
        p.vertexEdges[size_t(p.edges[e].second)].push_back(int(e));
    }
    for (size_t f = 0; f < p.faces.size(); ++f) {
        const auto& F = p.faces[f];
        std::set<int> once(F.begin(), F.end());
        for (int v : once) p.vertexFaces[size_t(v)].push_back(int(f));
        ON_3dPoint c(0, 0, 0);
        for (int v : once) c += p.pts[size_t(v)];
        p.faceCentre.push_back(once.empty() ? c : c / double(once.size()));
        p.faceNormal.push_back(newell(p.pts, F));
    }
    p.creased.resize(p.edges.size(), 0);
    p.corner.resize(p.pts.size(), 0);
    p.faceNames.resize(p.faces.size());
    ON_BoundingBox box;
    for (const auto& q : p.pts) box.Set(q, box.IsValid());
    p.size = box.IsValid() ? std::max(box.Diagonal().Length(), 1e-9) : 1;
}

PartTopo meshTopo(const ON_Mesh& m)
{
    PartTopo p;
    const ON_MeshTopology& top = m.Topology();
    for (int i = 0; i < top.m_topv.Count(); ++i) {
        const ON_MeshTopologyVertex& v = top.m_topv[i];
        p.pts.push_back(v.m_v_count > 0 ? ON_3dPoint(m.Vertex(v.m_vi[0])) : ON_3dPoint::Origin);
    }
    for (int i = 0; i < top.m_tope.Count(); ++i) {
        const ON_MeshTopologyEdge& e = top.m_tope[i];
        p.edges.push_back({e.m_topvi[0], e.m_topvi[1]});
        p.edgeFaces.push_back(std::vector<int>(e.m_topfi, e.m_topfi + e.m_topf_count));
    }
    for (int fi = 0; fi < m.m_F.Count(); ++fi) {
        const ON_MeshFace& f = m.m_F[fi];
        const int corners = f.IsTriangle() ? 3 : 4;
        std::vector<int> F, E;
        for (int k = 0; k < corners; ++k) F.push_back(top.m_topv_map[f.vi[k]]);
        if (fi < top.m_topf.Count())
            for (int k = 0; k < corners; ++k) E.push_back(top.m_topf[fi].m_topei[k]);
        p.faces.push_back(std::move(F));
        p.faceEdges.push_back(std::move(E));
    }
    finish(p);
    return p;
}

}  // namespace

PartTopo subdTopo(const ON_SubD& s)
{
    const SubDNumbering n = subdNumbering(s);
    PartTopo p;
    p.subd = true;
    p.pts = n.net.pts;
    p.faces = n.net.faces;
    p.edges = n.edges;
    p.edgeFaces.assign(p.edges.size(), {});
    for (size_t f = 0; f < p.faces.size(); ++f) {
        const auto& F = p.faces[f];
        std::vector<int> E;
        for (size_t i = 0; i < F.size(); ++i) {
            const int e = n.edgeIndex(F[i], F[(i + 1) % F.size()]);
            E.push_back(e);
            if (e >= 0) p.edgeFaces[size_t(e)].push_back(int(f));
        }
        p.faceEdges.push_back(std::move(E));
    }
    finish(p);
    for (size_t e = 0; e < p.edges.size(); ++e) p.creased[e] = n.net.creases.count(p.edges[e]) != 0;
    for (int v : n.net.corners)
        if (v >= 0 && v < int(p.corner.size())) p.corner[size_t(v)] = 1;
    return p;
}

std::optional<PartTopo> partTopo(const Object& o)
{
    std::optional<PartTopo> t;
    if (const auto* m = ON_Mesh::Cast(o.geometry.get())) t = meshTopo(*m);
    else if (const auto* s = ON_SubD::Cast(o.geometry.get())) t = subdTopo(*s);
    if (!t) return t;
    for (const auto& [f, l] : o.faceLabels) {
        if (f < 0 || size_t(f) >= t->faceNames.size()) continue;
        if (!l.name.empty()) t->faceNames[size_t(f)].push_back(lower(l.name));
        for (const std::string& tag : l.tags) t->faceNames[size_t(f)].push_back(lower(tag));
    }
    return t;
}

// ---- loops and rings -----------------------------------------------------------------------------------------------

namespace {

bool shareFace(const PartTopo& t, int e1, int e2)
{
    for (int f : t.edgeFaces[size_t(e1)])
        for (int g : t.edgeFaces[size_t(e2)])
            if (f == g) return true;
    return false;
}

// From edge e at its end v, the edge straight on: the one edge at v sharing no face with e (four edges round an inner
// point, three on an open edge with e open); -1 when there is none or more than one.
int straightOn(const PartTopo& t, int e, int v)
{
    int next = -1;
    // Along the boundary: the other open edge at v (round the corners of an open grid too).
    if (t.open(e)) {
        for (int g : t.vertexEdges[size_t(v)]) {
            if (g == e || !t.open(g)) continue;
            if (next >= 0) return -1;
            next = g;
        }
        return next;
    }
    for (int g : t.vertexEdges[size_t(v)]) {
        if (g == e || shareFace(t, g, e)) continue;
        if (t.open(e) != t.open(g)) continue;  // along the boundary stays on it; inside stays inside
        if (next >= 0) return -1;
        next = g;
    }
    if (next < 0) return -1;
    // An inner point needs four edges (else the loop's way on is not clear); an open edge's point three.
    const size_t valence = t.vertexEdges[size_t(v)].size();
    if (!t.open(e) && valence != 4) return -1;
    return next;
}

int otherEnd(const PartTopo& t, int e, int v) { return t.edges[size_t(e)].first == v ? t.edges[size_t(e)].second : t.edges[size_t(e)].first; }

// In four-sided face f, the side across from edge e; -1 when f is not four-sided.
int across(const PartTopo& t, int f, int e)
{
    const auto& E = t.faceEdges[size_t(f)];
    if (E.size() != 4) return -1;
    for (size_t i = 0; i < 4; ++i)
        if (E[i] == e) return E[(i + 2) % 4];
    return -1;
}

}  // namespace

std::vector<int> edgeLoop(const PartTopo& t, int e, bool* closed)
{
    if (closed) *closed = false;
    if (e < 0 || e >= int(t.edges.size())) return {};
    std::vector<int> fwd{e}, back;
    std::set<int> seen{e};
    auto walk = [&](int from, int v, std::vector<int>& out) {
        int cur = from;
        for (;;) {
            const int next = straightOn(t, cur, v);
            if (next < 0) return false;
            if (next == e) return true;  // round
            if (!seen.insert(next).second) return false;
            out.push_back(next);
            v = otherEnd(t, next, v);
            cur = next;
        }
    };
    const bool round = walk(e, t.edges[size_t(e)].second, fwd);
    if (closed) *closed = round;
    if (!round) walk(e, t.edges[size_t(e)].first, back);
    std::reverse(back.begin(), back.end());
    back.insert(back.end(), fwd.begin(), fwd.end());
    return back;
}

std::vector<int> edgeRing(const PartTopo& t, int e, std::vector<int>* faces, bool* closed)
{
    if (closed) *closed = false;
    if (faces) faces->clear();
    if (e < 0 || e >= int(t.edges.size())) return {};
    std::vector<int> out{e};
    std::set<int> seenE{e}, seenF;
    std::vector<int> fs;
    bool round = false;
    // Each way: across the face on that side, on through the face beyond the opposite side.
    const auto start = t.edgeFaces[size_t(e)];
    for (size_t side = 0; side < start.size() && !round; ++side) {
        int cur = e, f = start[side];
        std::vector<int> part, partF;
        for (;;) {
            if (!seenF.insert(f).second) break;
            const int opp = across(t, f, cur);
            if (opp < 0) break;
            partF.push_back(f);
            if (opp == e) {
                round = true;
                break;
            }
            if (!seenE.insert(opp).second) break;
            part.push_back(opp);
            int g = -1;
            for (int h : t.edgeFaces[size_t(opp)])
                if (h != f) g = h;
            if (g < 0) break;
            cur = opp, f = g;
        }
        if (side == 0) {
            out.insert(out.end(), part.begin(), part.end());
            fs.insert(fs.end(), partF.begin(), partF.end());
        } else {
            std::reverse(part.begin(), part.end());
            out.insert(out.begin(), part.begin(), part.end());
            std::reverse(partF.begin(), partF.end());
            fs.insert(fs.begin(), partF.begin(), partF.end());
        }
    }
    if (closed) *closed = round;
    if (faces) *faces = fs;
    return out;
}

// ---- the condition -------------------------------------------------------------------------------------------------

const std::vector<std::string>& whereKeys()
{
    static const std::vector<std::string> k = {"plane", "x", "y", "z", "side", "boundary", "loop", "ring", "normal", "angle", "box",
                                               "group", "group_border", "creased", "extraordinary", "outline", "tol",
                                               "centre", "center"};  // centre: card 39G3
    return k;
}

std::optional<ON_Plane> planeOf(const json::Value& v)
{
    auto vec = [](const json::Value* a) -> std::optional<ON_3dPoint> {
        if (!a || !a->isArray() || a->items.size() != 3) return std::nullopt;
        for (const auto& x : a->items)
            if (!x.isNumber()) return std::nullopt;
        return ON_3dPoint(a->items[0].n, a->items[1].n, a->items[2].n);
    };
    if (v.isString()) {
        std::string w = lower(v.s);
        if (!w.empty() && (w[0] == '+' || w[0] == '-')) w = w.substr(1);
        ON_3dVector n = w == "x" ? ON_3dVector::XAxis : w == "y" ? ON_3dVector::YAxis : w == "z" ? ON_3dVector::ZAxis : ON_3dVector::ZeroVector;
        if (n.IsZero()) return std::nullopt;
        if (!v.s.empty() && v.s[0] == '-') n = -n;
        return ON_Plane(ON_3dPoint::Origin, n);
    }
    if (!v.isObject()) return std::nullopt;
    const auto o = vec(v.get("origin")), n = vec(v.get("normal"));
    if (!o || !n) return std::nullopt;
    ON_3dVector nv(n->x, n->y, n->z);
    if (!nv.Unitize()) return std::nullopt;
    return ON_Plane(*o, nv);
}

std::optional<ON_Plane> objectMirrorPlane(const json::Value& v0, const std::vector<ON_3dPoint>& pts, const ON_Symmetry& sym, std::string* how)
{
    // Card FIT-D: "y:world" (the world plane y = 0) or "y:box" (the box centre) say which plane; plain "y" is the
    // Symmetry plane, else the world plane when the object reaches across it (a model being made symmetric about the
    // world: its box centre is off whenever one side has a part more), else the box centre.
    json::Value v = v0;
    int force = 0;  // 1 world, 2 box
    if (v.isString())
        if (const auto c = v.s.find(':'); c != std::string::npos) {
            const std::string tail = lower(v.s.substr(c + 1));
            force = tail == "world" ? 1 : tail == "box" ? 2 : -1;
            if (force < 0) return std::nullopt;
            v.s = v.s.substr(0, c);
        }
    auto plane = planeOf(v);
    if (!plane) return plane;
    auto say = [&](const std::string& w) {
        if (how) *how = w;
    };
    auto fmtN = [](double x) {
        char b[48];
        std::snprintf(b, sizeof b, "%.6g", std::abs(x) < 1e-9 ? 0.0 : x);
        return std::string(b);
    };
    if (!v.isString()) {
        say("the plane given, through " + fmtN(plane->origin.x) + "," + fmtN(plane->origin.y) + "," + fmtN(plane->origin.z));
        return plane;
    }
    std::string w = lower(v.s);
    if (!w.empty() && (w[0] == '+' || w[0] == '-')) w = w.substr(1);
    const int axis = w[0] - 'x';
    const std::string A(1, char('X' + axis));
    if (force == 1) {
        say("the world plane " + A + " = 0");
        return plane;
    }
    // The Symmetry setting's plane when it is a reflection square to this axis.
    if (force == 0 && sym.IsSet() && (sym.SymmetryType() == ON_Symmetry::Type::Reflect || sym.SymmetryType() == ON_Symmetry::Type::ReflectAndRotate)) {
        const ON_PlaneEquation e = sym.ReflectionPlane();
        const ON_3dVector n0(e.x, e.y, e.z);
        ON_3dVector n = n0;
        if (e.IsValid() && n.Unitize() && std::abs(n[axis]) > 1 - 1e-9) {
            ON_3dPoint o(0, 0, 0);
            o[axis] = -e.d / n0[axis];  // the point on the axis where e.x x + e.y y + e.z z + e.d = 0
            plane = ON_Plane(o, plane->zaxis);
            say("the SubD's Symmetry plane " + A + " = " + fmtN(o[axis]));
            return plane;
        }
    }
    ON_BoundingBox box;
    for (const auto& p : pts) box.Set(p, box.IsValid());
    if (!box.IsValid()) {
        say("the plane " + A + " = 0");
        return plane;
    }
    const double tol = 1e-6 * std::max(1.0, box.Diagonal().Length());
    if (force == 0 && box.m_min[axis] < -tol && box.m_max[axis] > tol) {
        say("the world plane " + A + " = 0 (the object reaches across it; \"" + w + ":box\" for its box centre " + fmtN(box.Center()[axis]) + ")");
        return plane;
    }
    ON_3dPoint o(0, 0, 0);
    o[axis] = box.Center()[axis];
    if (std::abs(o[axis]) < 1e-9 * std::max(1.0, box.Diagonal().Length())) o[axis] = 0;
    plane = ON_Plane(o, plane->zaxis);
    say("the plane " + A + " = " + fmtN(o[axis]) + " through the object's middle (its box centre; \"" + w +
        ":world\" for the world plane, or give {\"origin\", \"normal\"})");
    return plane;
}

namespace {

std::optional<ON_3dPoint> pointOf(const json::Value* a)
{
    if (!a || !a->isArray() || a->items.size() != 3) return std::nullopt;
    for (const auto& x : a->items)
        if (!x.isNumber()) return std::nullopt;
    return ON_3dPoint(a->items[0].n, a->items[1].n, a->items[2].n);
}

std::vector<int> pointsOf(const PartTopo& t, PartKind k, int i)
{
    if (k == PartKind::Vertex) return {i};
    if (k == PartKind::Edge) return {t.edges[size_t(i)].first, t.edges[size_t(i)].second};
    return t.faces[size_t(i)];
}

// Valence counted as the extraordinary test wants it: an open point's edges less one more (3 is regular there).
bool extraordinaryPoint(const PartTopo& t, int v)
{
    const size_t n = t.vertexEdges[size_t(v)].size();
    bool open = false;
    for (int e : t.vertexEdges[size_t(v)]) open = open || t.open(e);
    if (open) return n != 3 && n != 2;  // 2: a corner of an open grid
    return n != 4;
}

std::string numText(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return b;
}

}  // namespace

double partsWhereTolerance(const PartTopo& t, const json::Value& where)
{
    if (where.isObject())
        if (const json::Value* g = where.get("tol"); g && g->isNumber()) return std::fabs(g->n);
    double shortest = 1e300;
    for (const auto& [a, b] : t.edges)
        if (a >= 0 && b >= 0 && size_t(a) < t.pts.size() && size_t(b) < t.pts.size()) {
            const double d = t.pts[size_t(a)].DistanceTo(t.pts[size_t(b)]);
            if (d > 0) shortest = std::min(shortest, d);
        }
    double tol = 2e-3 * t.size;
    if (shortest < 1e300) tol = std::min(tol, 0.2 * shortest);
    return std::max(tol, 1e-4 * t.size);
}

std::optional<std::vector<int>> partsWhere(const PartTopo& t, PartKind k, const json::Value& where, std::string* why)
{
    auto bad = [&](const std::string& w) -> std::optional<std::vector<int>> {
        if (why) *why = w;
        return std::nullopt;
    };
    if (!where.isObject()) return bad("where is an object of conditions, e.g. {\"z\": 0, \"boundary\": true}.");
    for (const auto& [key, v] : where.fields)
        if (std::find(whereKeys().begin(), whereKeys().end(), key) == whereKeys().end()) {
            std::string all;
            for (const auto& w : whereKeys()) all += (all.empty() ? "" : ", ") + w;
            return bad("where does not know '" + key + "' (it takes " + all + ").");
        }
    const double tol = partsWhereTolerance(t, where);
    const int total = t.count(k);
    std::vector<char> keep(size_t(total), 1);
    auto only = [&](const std::set<int>& allowed) {
        for (int i = 0; i < total; ++i)
            if (!allowed.count(i)) keep[size_t(i)] = 0;
    };
    // plane (or x / y / z)
    std::optional<ON_Plane> plane;
    if (const json::Value* p = where.get("plane")) {
        plane = planeOf(*p);
        if (!plane) return bad("plane is {\"origin\": [x, y, z], \"normal\": [x, y, z]} (or give \"z\": 0 for the plane z = 0).");
    }
    for (const char* axis : {"x", "y", "z"})
        if (const json::Value* a = where.get(axis)) {
            if (!a->isNumber()) return bad(std::string(axis) + " is a number: the plane " + axis + " = that.");
            if (plane) return bad("give one plane (plane, x, y or z).");
            ON_3dPoint o(0, 0, 0);
            ON_3dVector n(0, 0, 0);
            const int i = axis[0] - 'x';
            o[i] = a->n;
            n[i] = 1;
            plane = ON_Plane(o, n);
        }
    if (plane)
        for (int i = 0; i < total; ++i)
            for (int v : pointsOf(t, k, i))
                if (std::fabs(plane->DistanceTo(t.pts[size_t(v)])) > tol) {
                    keep[size_t(i)] = 0;
                    break;
                }
    // Card 37E: outline=true with a plane (z: 0 ...): the outer border of the faces lying in it (a footprint's rim, not the
    // edges across the bottom); edges and points on it, or the faces along it.
    if (const json::Value* ol = where.get("outline")) {
        if (!ol->isBool()) return bad("outline is true or false (with a plane: x, y, z or plane).");
        if (ol->b) {
            if (!plane) return bad("outline goes with a plane (\"z\": 0, or plane={...}): the border of the faces lying in it.");
            std::vector<char> inPlane(t.faces.size(), 0);
            bool any = false;
            for (size_t f = 0; f < t.faces.size(); ++f) {
                bool all = !t.faces[f].empty();
                for (int v : t.faces[f]) all = all && std::fabs(plane->DistanceTo(t.pts[size_t(v)])) <= tol;
                inPlane[f] = all;
                any = any || all;
            }
            if (!any) return bad("no faces lie in that plane, so it has no outline (list_faces shows where they are).");
            std::set<int> allowed;
            for (size_t e = 0; e < t.edges.size(); ++e) {
                int in = 0, out = 0;
                for (int f : t.edgeFaces[e]) (inPlane[size_t(f)] ? in : out)++;
                if (in == 0 || (out == 0 && t.edgeFaces[e].size() > 1)) continue;
                if (k == PartKind::Edge) allowed.insert(int(e));
                else if (k == PartKind::Vertex) allowed.insert(t.edges[e].first), allowed.insert(t.edges[e].second);
                else
                    for (int f : t.edgeFaces[e])
                        if (inPlane[size_t(f)]) allowed.insert(f);
            }
            only(allowed);
        }
    }
    // Card 39G3: "centre": {"z": 300} (any of x, y, z): the part's centre (as list_faces gives it) is there, whatever its
    // corners do: a SubD cylinder's side faces round the height 300, which "z": 300 (every corner on the plane) does not take.
    for (const char* ck : {"centre", "center"})
        if (const json::Value* c = where.get(ck)) {
            const char* form = "centre is {\"z\": 300} (any of x, y, z): the parts whose centre is there.";
            if (!c->isObject() || c->fields.empty()) return bad(form);
            for (const auto& [axis, v] : c->fields) {
                if ((axis != "x" && axis != "y" && axis != "z") || !v.isNumber()) return bad(form);
                const int a = axis[0] - 'x';
                for (int i = 0; i < total; ++i)
                    if (std::fabs(t.centre(k, i)[a] - v.n) > tol) keep[size_t(i)] = 0;
            }
        }
    if (const json::Value* s = where.get("side")) {
        const auto side = planeOf(*s);
        if (!side) return bad("side is \"+x\", \"-x\", \"+y\" ... or {\"origin\": [x, y, z], \"normal\": [x, y, z]}: the parts on the side the normal points to.");
        for (int i = 0; i < total; ++i)
            if (side->DistanceTo(t.centre(k, i)) <= (where.get("tol") ? tol : 1e-4 * t.size)) keep[size_t(i)] = 0;  // 39K-bug: as before
    }
    if (const json::Value* b = where.get("boundary")) {
        if (!b->isBool()) return bad("boundary is true or false.");
        for (int i = 0; i < total; ++i) {
            bool on = false;
            if (k == PartKind::Edge) on = t.open(i);
            else if (k == PartKind::Face)
                for (int e : t.faceEdges[size_t(i)]) on = on || (e >= 0 && t.open(e));
            else
                for (int e : t.vertexEdges[size_t(i)]) on = on || t.open(e);
            if (on != b->b) keep[size_t(i)] = 0;
        }
    }
    for (const char* key : {"loop", "ring"})
        if (const json::Value* s = where.get(key)) {
            if (!s->isNumber() || s->n < 0 || s->n >= double(t.edges.size()))
                return bad(std::string(key) + " is an edge index (list_edges; 0-" + std::to_string(int(t.edges.size()) - 1) + "): the " + key +
                           " through that edge.");
            const int seed = int(s->n);
            std::vector<int> ringFaces;
            const std::vector<int> edges = std::string(key) == "loop" ? edgeLoop(t, seed) : edgeRing(t, seed, &ringFaces);
            std::set<int> allowed;
            if (k == PartKind::Edge) allowed.insert(edges.begin(), edges.end());
            else if (k == PartKind::Vertex)
                for (int e : edges) allowed.insert(t.edges[size_t(e)].first), allowed.insert(t.edges[size_t(e)].second);
            else if (std::string(key) == "ring") allowed.insert(ringFaces.begin(), ringFaces.end());
            else
                for (int e : edges)
                    for (int f : t.edgeFaces[size_t(e)]) allowed.insert(f);
            only(allowed);
        }
    if (const json::Value* n = where.get("normal")) {
        const auto p = pointOf(n);
        ON_3dVector d = p ? ON_3dVector(p->x, p->y, p->z) : ON_3dVector::ZeroVector;
        if (!d.Unitize()) return bad("normal is a direction [x, y, z], not all 0.");
        const double angle = where.get("angle") && where.get("angle")->isNumber() ? where.get("angle")->n : 30;
        const double cosMin = std::cos(std::clamp(angle, 0.0, 180.0) * ON_PI / 180) - 1e-9;
        for (int i = 0; i < total; ++i)
            if (!(t.normal(k, i) * d >= cosMin)) keep[size_t(i)] = 0;
    } else if (where.get("angle")) {
        return bad("angle goes with normal.");
    }
    if (const json::Value* b = where.get("box")) {
        const auto mn = b->isObject() ? pointOf(b->get("min")) : std::nullopt;
        const auto mx = b->isObject() ? pointOf(b->get("max")) : std::nullopt;
        if (!mn || !mx) return bad("box is {\"min\": [x, y, z], \"max\": [x, y, z]}.");
        ON_BoundingBox box(*mn, *mx);
        // Card 39K-bug: a box's own bounds are exact: grown by tol= when given, else only by 1e-4 of the size (not the
        // larger tolerance in scale used for planes and centre values: a box just under the top stays under it).
        const double boxTol = where.get("tol") && where.get("tol")->isNumber() ? tol : 1e-4 * t.size;
        box.m_min -= ON_3dVector(boxTol, boxTol, boxTol);
        box.m_max += ON_3dVector(boxTol, boxTol, boxTol);
        for (int i = 0; i < total; ++i)
            if (!box.IsPointIn(t.centre(k, i))) keep[size_t(i)] = 0;
    }
    if (const json::Value* g = where.get("group")) {
        if (!g->isString() || g->s.empty()) return bad("group is a face group's name (name_object faces=[...] name=...).");
        const std::string name = lower(g->s);
        std::set<int> faces;
        for (size_t f = 0; f < t.faces.size(); ++f)
            if (t.inGroup(int(f), name)) faces.insert(int(f));
        if (faces.empty()) return bad("no faces are named or tagged '" + g->s + "' (name_object faces=[...] name=\"" + g->s + "\" names a group).");
        std::set<int> allowed;
        for (int f : faces) {
            if (k == PartKind::Face) allowed.insert(f);
            else if (k == PartKind::Vertex) allowed.insert(t.faces[size_t(f)].begin(), t.faces[size_t(f)].end());
            else
                for (int e : t.faceEdges[size_t(f)])
                    if (e >= 0) allowed.insert(e);
        }
        only(allowed);
    }
    if (const json::Value* g = where.get("group_border")) {
        if (!g->isString() || g->s.empty()) return bad("group_border is a face group's name: the edges between it and the rest.");
        const std::string name = lower(g->s);
        std::set<int> border;
        bool any = false;
        for (size_t e = 0; e < t.edges.size(); ++e) {
            int in = 0, out = 0;
            for (int f : t.edgeFaces[e]) (t.inGroup(f, name) ? in : out)++;
            any = any || in > 0;
            if (in > 0 && (out > 0 || t.edgeFaces[e].size() == 1)) border.insert(int(e));
        }
        if (!any) return bad("no faces are named or tagged '" + g->s + "'.");
        std::set<int> allowed;
        for (int e : border) {
            if (k == PartKind::Edge) allowed.insert(e);
            else if (k == PartKind::Vertex) allowed.insert(t.edges[size_t(e)].first), allowed.insert(t.edges[size_t(e)].second);
            else
                for (int f : t.edgeFaces[size_t(e)])
                    if (t.inGroup(f, name)) allowed.insert(f);
        }
        only(allowed);
    }
    if (const json::Value* c = where.get("creased")) {
        if (!c->isBool()) return bad("creased is true or false.");
        for (int i = 0; i < total; ++i) {
            bool on = false;
            if (k == PartKind::Edge) on = t.creased[size_t(i)];
            else if (k == PartKind::Vertex)
                for (int e : t.vertexEdges[size_t(i)]) on = on || t.creased[size_t(e)];
            else
                for (int e : t.faceEdges[size_t(i)]) on = on || (e >= 0 && t.creased[size_t(e)]);
            if (on != c->b) keep[size_t(i)] = 0;
        }
    }
    if (const json::Value* x = where.get("extraordinary")) {
        if (!x->isBool()) return bad("extraordinary is true or false.");
        for (int i = 0; i < total; ++i) {
            bool on = false;
            if (k == PartKind::Vertex) on = extraordinaryPoint(t, i);
            else if (k == PartKind::Face) on = t.faces[size_t(i)].size() != 4;
            else on = extraordinaryPoint(t, t.edges[size_t(i)].first) || extraordinaryPoint(t, t.edges[size_t(i)].second);
            if (on != x->b) keep[size_t(i)] = 0;
        }
    }
    std::vector<int> out;
    for (int i = 0; i < total; ++i)
        if (keep[size_t(i)]) out.push_back(i);
    return out;
}

// Card 39G3: when a condition picks nothing, the parts nearest to its place (plane, centre or box).
std::string partsWhereNearest(const PartTopo& t, PartKind k, const json::Value& where, int n)
{
    if (!where.isObject()) return {};
    const double tol = partsWhereTolerance(t, where);
    const int total = t.count(k);
    if (total == 0) return {};
    std::optional<ON_Plane> plane;
    std::string planeSaid;
    if (const json::Value* p = where.get("plane")) plane = planeOf(*p), planeSaid = "the plane";
    for (const char* axis : {"x", "y", "z"})
        if (const json::Value* a = where.get(axis); a && a->isNumber() && !plane) {
            ON_3dPoint o(0, 0, 0);
            ON_3dVector nv(0, 0, 0);
            o[axis[0] - 'x'] = a->n;
            nv[axis[0] - 'x'] = 1;
            plane = ON_Plane(o, nv);
            planeSaid = std::string(axis) + " = " + numText(a->n);
        }
    std::vector<std::pair<int, double>> centreAt;  // centre: axis and value
    for (const char* ck : {"centre", "center"})
        if (const json::Value* c = where.get(ck); c && c->isObject())
            for (const auto& [axis, v] : c->fields)
                if ((axis == "x" || axis == "y" || axis == "z") && v.isNumber()) centreAt.push_back({axis[0] - 'x', v.n});
    std::optional<ON_BoundingBox> box;
    if (const json::Value* b = where.get("box"); b && b->isObject()) {
        const auto mn = pointOf(b->get("min")), mx = pointOf(b->get("max"));
        if (mn && mx) box = ON_BoundingBox(*mn, *mx);
    }
    if (!plane && centreAt.empty() && !box) return {};
    const char* word = k == PartKind::Face ? "face" : k == PartKind::Edge ? "edge" : "vertex";
    const double tiny = 1e-7 * std::max(1.0, t.size);
    auto clean = [&](double v) { return numText(std::fabs(v) < tiny ? 0.0 : v); };
    auto pt = [&](const ON_3dPoint& p) { return "(" + clean(p.x) + ", " + clean(p.y) + ", " + clean(p.z) + ")"; };
    // How far each part's centre is from the place (the plane, the values, the box); with a plane, its farthest point
    // too (the plane takes a part only when every point of it is on it).
    std::vector<std::pair<double, int>> far;
    std::vector<double> farPoint(size_t(total), 0.0);
    int centreOnPlane = 0;
    for (int i = 0; i < total; ++i) {
        const ON_3dPoint c = t.centre(k, i);
        double d = 0;
        if (plane) {
            for (int v : pointsOf(t, k, i)) farPoint[size_t(i)] = std::max(farPoint[size_t(i)], std::fabs(plane->DistanceTo(t.pts[size_t(v)])));
            d = std::fabs(plane->DistanceTo(c));
            if (d <= tol && farPoint[size_t(i)] > tol) ++centreOnPlane;
        }
        for (const auto& [a, v] : centreAt) d = std::max(d, std::fabs(c[a] - v));
        if (box) d = std::max(d, box->IsPointIn(c) ? 0.0 : c.DistanceTo(box->ClosestPoint(c)));
        far.push_back({d, i});
    }
    std::sort(far.begin(), far.end());
    const std::string words = k == PartKind::Vertex ? "vertices" : std::string(word) + "s";
    std::string s = "Nearest " + words + ":";
    for (int j = 0; j < std::min<int>(n, int(far.size())); ++j) {
        const int i = far[size_t(j)].second;
        s += std::string(j ? ";" : "") + " " + word + " " + std::to_string(i) + " centre " + pt(t.centre(k, i)) + ", " + clean(far[size_t(j)].first) + " off" +
             (plane && k != PartKind::Vertex ? " (its farthest point " + clean(farPoint[size_t(i)]) + ")" : "");
    }
    s += ".";
    if (plane)
        s += " " + planeSaid + " takes the " + words + " lying in that plane (every point of one within tol " + numText(tol) + ").";
    if (centreOnPlane > 0 && k != PartKind::Vertex) {
        s += " " + std::to_string(centreOnPlane) + " " + (centreOnPlane == 1 ? std::string(word) + " has its" : words + " have their") +
             " centre on it without lying in it (" + (k == PartKind::Face ? "a side face across the plane" : "an edge across it") + ")";
        if (planeSaid != "the plane")
            s += ": where={\"centre\": {\"" + planeSaid.substr(0, 1) + "\": " + planeSaid.substr(4) + "}} picks by centre";
        s += ".";
    }
    return s;
}

// ---- symmetry ------------------------------------------------------------------------------------------------------

std::vector<int> mirrorPartners(const PartTopo& t, PartKind k, const std::vector<int>& parts, const ON_Plane& mirror, double tol)
{
    ON_Xform m;
    m.Mirror(mirror.origin, mirror.zaxis);
    // Points first: each point's partner by position.
    std::vector<int> pointPartner(t.pts.size(), -1);
    auto partnerOfPoint = [&](int v) {
        if (pointPartner[size_t(v)] != -1) return pointPartner[size_t(v)];
        ON_3dPoint q = t.pts[size_t(v)];
        q.Transform(m);
        int best = -2;
        double bd = tol;
        for (size_t j = 0; j < t.pts.size(); ++j)
            if (const double d = t.pts[j].DistanceTo(q); d <= bd) bd = d, best = int(j);
        pointPartner[size_t(v)] = best;
        return best;
    };
    std::vector<int> out;
    for (int i : parts) {
        if (i < 0 || i >= t.count(k)) {
            out.push_back(-1);
            continue;
        }
        if (k == PartKind::Vertex) {
            const int p = partnerOfPoint(i);
            out.push_back(p < 0 ? -1 : p);
        } else if (k == PartKind::Edge) {
            const int a = partnerOfPoint(t.edges[size_t(i)].first), b = partnerOfPoint(t.edges[size_t(i)].second);
            out.push_back(a < 0 || b < 0 ? -1 : t.edgeOf(a, b));
        } else {
            std::set<int> want;
            bool ok = true;
            for (int v : t.faces[size_t(i)]) {
                const int p = partnerOfPoint(v);
                if (p < 0) ok = false;
                want.insert(p);
            }
            int found = -1;
            if (ok && !want.empty())
                for (int f : t.vertexFaces[size_t(*want.begin())])
                    if (std::set<int>(t.faces[size_t(f)].begin(), t.faces[size_t(f)].end()) == want) found = f;
            out.push_back(found);
        }
    }
    return out;
}

std::string SymmetryReport::text() const
{
    if (symmetric) return "symmetric (every point has its mirror partner; worst " + numText(worst) + ")";
    return "not symmetric: " + std::to_string(unmatched) + " point" + (unmatched == 1 ? "" : "s") + " without a mirror partner, worst " +
           numText(worst) + " off" + (worstAt.IsValid() ? " at " + numText(worstAt.x) + "," + numText(worstAt.y) + "," + numText(worstAt.z) : std::string());
}

SymmetryReport symmetryOf(const std::vector<ON_3dPoint>& pts, const ON_Plane& mirror, double tol)
{
    ON_Xform m;
    m.Mirror(mirror.origin, mirror.zaxis);
    return symmetryOf(pts, m, tol);
}

SymmetryReport symmetryOf(const std::vector<ON_3dPoint>& pts, const ON_Xform& m, double tol)
{
    SymmetryReport r;
    for (const ON_3dPoint& p : pts) {
        ON_3dPoint q = p;
        q.Transform(m);
        double best = ON_DBL_MAX;
        for (const ON_3dPoint& o : pts) best = std::min(best, o.DistanceTo(q));
        if (best > tol) ++r.unmatched;
        if (best > r.worst) r.worst = best, r.worstAt = p;
    }
    r.symmetric = r.unmatched == 0;
    return r;
}

// ---- quality -------------------------------------------------------------------------------------------------------

SubDQuality subdQuality(const PartTopo& t)
{
    SubDQuality q;
    q.valence.resize(t.pts.size());
    for (size_t v = 0; v < t.pts.size(); ++v) {
        q.valence[v] = int(t.vertexEdges[v].size());
        if (!t.vertexEdges[v].empty() && extraordinaryPoint(t, int(v))) q.extraordinary.push_back(int(v));
        if (t.corner[v]) ++q.corners;
    }
    for (const auto& F : t.faces) (F.size() == 3 ? q.triangles : F.size() == 4 ? q.quads : q.ngons)++;
    for (size_t e = 0; e < t.edges.size(); ++e) {
        if (t.open(int(e))) ++q.open;
        else if (t.creased[e]) ++q.creased;
        else ++q.smooth;
    }
    for (const auto& names : t.faceNames)
        for (const std::string& n : names) ++q.groups[n];
    return q;
}

std::string SubDNurbsContinuity::text() const
{
    if (!measured) return "not measured: " + why;
    char b[320];
    std::snprintf(b, sizeof b, "%d seams: %d G2, %d G1, %d G0%s; worst angle %.3g deg", seams, g2, g1, g0,
                  gap ? (", " + std::to_string(gap) + " apart").c_str() : "", worstAngle);
    std::string t = b;
    if (worstAt.IsValid()) {
        std::snprintf(b, sizeof b, " at %.6g,%.6g,%.6g", worstAt.x, worstAt.y, worstAt.z);
        t += b;
    }
    return t;
}

// 2026-12-23 (roadmap item 15): what was measured is kept for the geometries still alive (a SubD's geometry is replaced
// when it is edited), up to 256 of them: it was the last one only, so reading two SubDs in turn measured each again.
namespace {
struct ContinuityKept {
    std::weak_ptr<const ON_Geometry> geometry;
    double tol = 0;
    SubDNurbsContinuity result;
};
std::mutex& continuityLock()
{
    static std::mutex m;
    return m;
}
std::vector<ContinuityKept>& continuityKept()
{
    static std::vector<ContinuityKept> v;
    return v;
}
}  // namespace

bool subdNurbsContinuityKnown(const std::shared_ptr<const ON_Geometry>& g, double tol, SubDNurbsContinuity* out)
{
    std::lock_guard<std::mutex> hold(continuityLock());
    for (const ContinuityKept& k : continuityKept())
        if (k.tol == tol && k.geometry.lock() == g) {
            if (out) *out = k.result;
            return true;
        }
    return false;
}

SubDNurbsContinuity subdNurbsContinuity(const std::shared_ptr<const ON_Geometry>& g, double tol)
{
    SubDNurbsContinuity c;
    const auto* sd = g ? ON_SubD::Cast(g.get()) : nullptr;
    if (!sd) {
        c.why = "not a SubD";
        return c;
    }
    if (subdNurbsContinuityKnown(g, tol, &c)) return c;
    const double asked = tol;
    tol = std::max(tol, 1e-9);
    std::string why;
    auto brep = subdToBrep(*sd, tol, nullptr, &why);
    if (!brep) {
        c.why = "its NURBS form could not be made: " + why;
        return c;
    }
    QualityLimits lim;
    lim.distance = 10 * tol;
    lim.size = brep->BoundingBox().Diagonal().Length();
    const int edges = brep->m_E.Count();
    for (const SeamQuality& q : polysurfaceSeams(*brep, lim, edges > 2000 ? 6 : 10)) {
        if (q.open || !q.measured) continue;
        ++c.seams;
        if (q.level == "G2") ++c.g2;
        else if (q.level == "G1") ++c.g1;
        else if (q.level == "G0") ++c.g0;
        else ++c.gap;
        if (q.angle > c.worstAngle) c.worstAngle = q.angle, c.worstAt = q.angleAt;
    }
    c.measured = true;
    std::lock_guard<std::mutex> hold(continuityLock());
    auto& kept = continuityKept();
    kept.erase(std::remove_if(kept.begin(), kept.end(), [](const ContinuityKept& k) { return k.geometry.expired(); }), kept.end());
    if (kept.size() >= 256) kept.erase(kept.begin());  // the oldest
    kept.push_back({g, asked, c});
    return c;
}

// Card 35L-B (docs/commands/ai_modeling_logic.md): the cage's Euler count (genus g, openings b) on the row, and on the
// extraordinary points' entry those sitting where the cage bends sharply.
static void addCageChecks(const PartTopo& t, const std::vector<int>& extraordinary, Info& row, Info& x)
{
    const CageTopology c = cageTopology(t);
    Info k = Info::mapOf();
    k.set("genus", Info::of(c.genus));
    k.set("openings", Info::of(c.openings));
    k.set("pieces", Info::of(c.pieces));
    k.set("euler", Info::of(c.euler));
    k.set("summary", Info::of(c.text()));
    k.set("note", Info::of("chi = V - E + F = 2 - 2g - b for each piece: g holes through (a mug's handle: 1), b openings (a cup's rim: 1); "
                           "if they are not what was meant, the cage was built wrong (a bridge missing, a face left out)"));
    row.set("topology", std::move(k));
    double typical = 0;
    const auto sharp = sharpExtraordinary(t, extraordinary, &typical);
    if (sharp.empty()) return;
    std::vector<Info> list;
    for (size_t i = 0; i < sharp.size() && i < 8; ++i) {
        Info p = Info::mapOf();
        p.set("vertex", Info::of(sharp[i].vertex));
        p.set("valence", Info::of(sharp[i].valence));
        p.set("bend_degrees", Info::of(sharp[i].bendDegrees));
        p.set("point", Info::of(sharp[i].point));
        list.push_back(std::move(p));
    }
    x.set("in_sharp_places", Info::listOf(std::move(list)));
    x.set("sharp_note", Info::of(std::to_string(sharp.size()) + " extraordinary point" + (sharp.size() == 1 ? "" : "s") +
                                 " where the cage bends sharply (more than twice its typical " + std::to_string(int(std::lround(typical))) +
                                 " degrees between neighbouring faces): the smooth surface shows a small unevenness there. Move "
                                 "them to a gentle transition (slide the edge loops, or build the cage so the 3- and 5-edge points "
                                 "fall where the form changes slowly)."));
}

void addSubDQuality(const Object& o, Info& row, double tol)
{
    if (!ON_SubD::Cast(o.geometry.get())) return;
    const auto t = partTopo(o);
    if (!t) return;
    const SubDQuality q = subdQuality(*t);
    Info x = Info::mapOf();
    x.set("count", Info::of(int(q.extraordinary.size())));
    std::vector<Info> where;
    for (size_t i = 0; i < q.extraordinary.size() && i < 12; ++i) {
        const int v = q.extraordinary[i];
        Info p = Info::mapOf();
        p.set("vertex", Info::of(v));
        p.set("valence", Info::of(q.valence[size_t(v)]));
        p.set("point", Info::of(t->pts[size_t(v)]));
        where.push_back(std::move(p));
    }
    x.set("first", Info::listOf(std::move(where)));
    x.set("note", Info::of("points with other than 4 edges (3 on an open edge); list_vertices where={\"extraordinary\": true} lists them all"));
    addCageChecks(*t, q.extraordinary, row, x);  // card 35L-B: genus and openings; extraordinary points in sharp places
    row.set("extraordinary_vertices", std::move(x));
    Info e = Info::mapOf();
    e.set("creased", Info::of(q.creased));
    e.set("smooth", Info::of(q.smooth));
    e.set("open", Info::of(q.open));
    row.set("edges_by_kind", std::move(e));
    Info f = Info::mapOf();
    f.set("quads", Info::of(q.quads));
    f.set("triangles", Info::of(q.triangles));
    f.set("ngons", Info::of(q.ngons));
    row.set("faces_by_corners", std::move(f));
    if (!q.groups.empty()) {
        Info g = Info::mapOf();
        for (const auto& [n, c] : q.groups) g.set(n, Info::of(c));
        row.set("face_groups", std::move(g));
    }
    // Batch 35: the NURBS form's seams (what check continuity measures on a SubD), up to 1000 faces. Card 39Y: was 3000;
    // a QuadRemesh draft of a generated chair (1903 faces) took get_object from 870 MB to over 3.8 GB making it.
    // 2026-12-23 (roadmap item 15): measured here only up to 150 faces, or when it is already known. Making the NURBS form
    // and joining it grows faster than the faces: 96 faces 0.15 s, 216 0.55 s, 384 1.2 s, 600 2 s, and get_object is
    // what an AI client reads before every change. check checks=["continuity"] measures any size.
    const auto* sdq = ON_SubD::Cast(o.geometry.get());
    const bool measureHere = sdq && (sdq->FaceCount() <= 150 || subdNurbsContinuityKnown(o.geometry, tol, nullptr));
    if (sdq && !measureHere) {
        Info n = Info::mapOf();
        n.set("summary", Info::of("not measured here: " + std::to_string(sdq->FaceCount()) + " faces (over 150: making its NURBS form takes " +
                                  (sdq->FaceCount() > 1000 ? "long and is heavy" : "a second or more") +
                                  "); check checks=[\"continuity\"] measures it"));
        row.set("nurbs_continuity", std::move(n));
    }
    if (const auto* sd = sdq; sd && measureHere) {
        const SubDNurbsContinuity c = subdNurbsContinuity(o.geometry, tol);
        Info n = Info::mapOf();
        if (c.measured) {
            n.set("seams", Info::of(c.seams));
            n.set("G2", Info::of(c.g2));
            n.set("G1", Info::of(c.g1));
            n.set("G0", Info::of(c.g0));
            if (c.gap) n.set("apart", Info::of(c.gap));
            n.set("worst_angle_degrees", Info::of(c.worstAngle));
            if (c.worstAt.IsValid()) n.set("worst_at", Info::of(c.worstAt));
        }
        n.set("summary", Info::of(c.text()));
        n.set("note", Info::of("the NURBS form ToNURBS makes (a patch a control face), its seams as check continuity grades them (G1: "
                               "within 2 degrees); the smooth SubD itself is G1 everywhere except at creases"));
        row.set("nurbs_continuity", std::move(n));
    }
}

// ---- face groups ---------------------------------------------------------------------------------------------------

bool placeSubDFaceLabel(const ON_SubD& s, int face, FaceLabel& label)
{
    const SubDNet net = subdNet(s);
    if (face < 0 || size_t(face) >= net.faces.size()) return false;
    label.where = net.center(face);
    label.normal = net.normal(face);
    return true;
}

namespace {

// A face's corners as a key: their points rounded to a grid of `tol`, sorted.
std::vector<std::array<long long, 3>> cornerKey(const SubDNet& net, int f, double tol)
{
    std::vector<std::array<long long, 3>> k;
    for (int v : net.faces[size_t(f)]) {
        const ON_3dPoint& p = net.pts[size_t(v)];
        k.push_back({std::llround(p.x / tol), std::llround(p.y / tol), std::llround(p.z / tol)});
    }
    std::sort(k.begin(), k.end());
    return k;
}

// Whether point p (projected onto face f's plane) lies inside f's outline, and near its plane.
bool overFace(const SubDNet& net, int f, const ON_3dPoint& p)
{
    const auto& F = net.faces[size_t(f)];
    const ON_3dVector n = net.normal(f);
    const ON_3dPoint c = net.center(f);
    double reach = 0;
    for (int v : F) reach = std::max(reach, net.pts[size_t(v)].DistanceTo(c));
    if (std::fabs((p - c) * n) > 0.05 * reach + 1e-9) return false;
    ON_Plane pl(c, n);
    ON_2dPoint q;
    double u, w;
    pl.ClosestPointTo(p, &u, &w);
    q = ON_2dPoint(u, w);
    bool in = false;
    for (size_t i = 0, j = F.size() - 1; i < F.size(); j = i++) {
        double ui, wi, uj, wj;
        pl.ClosestPointTo(net.pts[size_t(F[i])], &ui, &wi);
        pl.ClosestPointTo(net.pts[size_t(F[j])], &uj, &wj);
        if ((wi > q.y) != (wj > q.y) && q.x < (uj - ui) * (q.y - wi) / (wj - wi) + ui) in = !in;
    }
    return in;
}

}  // namespace

std::map<int, FaceLabel> followSubDFaceLabels(const ON_SubD& before, const ON_SubD& after, const std::map<int, FaceLabel>& labels,
                                              double tol)
{
    const SubDNet n0 = subdNet(before), n1 = subdNet(after);
    std::map<int, FaceLabel> out;
    auto put = [&](int f, const FaceLabel& l) {
        FaceLabel x = l;
        x.where = n1.center(f);
        x.normal = n1.normal(f);
        out[f] = x;
    };
    // The same net with its points moved: every face keeps its number.
    if (n0.faces == n1.faces) {
        for (const auto& [f, l] : labels)
            if (f >= 0 && size_t(f) < n1.faces.size()) put(f, l);
        return out;
    }
    double size = 0;
    for (const auto& p : n1.pts) size = std::max(size, std::max({std::fabs(p.x), std::fabs(p.y), std::fabs(p.z)}));
    const double grid = std::max(tol, 1e-9 * std::max(size, 1.0));
    std::map<std::vector<std::array<long long, 3>>, int> oldByKey;
    for (size_t f = 0; f < n0.faces.size(); ++f) oldByKey[cornerKey(n0, int(f), grid)] = int(f);
    std::vector<int> newToOld(n1.faces.size(), -1);
    std::set<int> oldMatched;
    // 1. Faces with the same corners.
    for (size_t f = 0; f < n1.faces.size(); ++f)
        if (const auto it = oldByKey.find(cornerKey(n1, int(f), grid)); it != oldByKey.end()) {
            newToOld[f] = it->second;
            oldMatched.insert(it->second);
        }
    // 2. A labelled face whose corners are nowhere now, and a face with its number and as many corners that is new:
    // the same face moved (ExtrudeSubD's tops keep their numbers). Only for an edit that left most faces where they
    // were (a whole SubD subdivided moves every point: its labels go by place, below).
    const bool local = 2 * oldMatched.size() >= n0.faces.size();
    for (const auto& [f, l] : labels) {
        if (!local) break;
        if (oldMatched.count(f) || f < 0 || size_t(f) >= n1.faces.size() || size_t(f) >= n0.faces.size()) continue;
        if (newToOld[size_t(f)] >= 0 || n1.faces[size_t(f)].size() != n0.faces[size_t(f)].size()) continue;
        newToOld[size_t(f)] = f;
        oldMatched.insert(f);
    }
    for (size_t f = 0; f < n1.faces.size(); ++f)
        if (newToOld[f] >= 0)
            if (const auto it = labels.find(newToOld[f]); it != labels.end()) put(int(f), it->second);
    // 3. New faces lying over a labelled old face that is gone (cut into pieces): its label.
    for (const auto& [f, l] : labels) {
        if (oldMatched.count(f) || f < 0 || size_t(f) >= n0.faces.size()) continue;
        const ON_3dVector n = n0.normal(f);
        for (size_t g = 0; g < n1.faces.size(); ++g)
            if (newToOld[g] < 0 && !out.count(int(g)) && n1.normal(int(g)) * n > 0.95 && overFace(n0, f, n1.center(int(g)))) put(int(g), l);
    }
    return out;
}

std::vector<int> groupFaces(const Object& o, const std::string& name)
{
    const std::string want = lower(name);
    std::vector<int> out;
    for (const auto& [f, l] : o.faceLabels) {
        bool in = lower(l.name) == want;
        for (const std::string& t : l.tags) in = in || lower(t) == want;
        if (in) out.push_back(f);
    }
    return out;
}

std::map<std::string, int> faceGroups(const Object& o)
{
    std::map<std::string, int> out;
    for (const auto& [f, l] : o.faceLabels) {
        if (!l.name.empty()) ++out[lower(l.name)];
        for (const std::string& t : l.tags) ++out[lower(t)];
    }
    return out;
}

}  // namespace dn
