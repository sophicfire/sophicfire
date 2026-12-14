// Copyright (c) 2026 Wendong Wang
// SPDX-License-Identifier: MPL-2.0
#include "core/SketchModel.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <set>
#include <sstream>

#include "core/Document.h"

namespace dn {

namespace {

ON_3dVector newell(const std::vector<ON_3dPoint>& pts)
{
    ON_3dVector n(0, 0, 0);
    for (size_t i = 0; i < pts.size(); ++i) {
        const ON_3dPoint& a = pts[i];
        const ON_3dPoint& b = pts[(i + 1) % pts.size()];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n;
}

// Plane coordinates of p.
ON_2dPoint uv(const ON_Plane& pl, const ON_3dPoint& p)
{
    const ON_3dVector d = p - pl.origin;
    return ON_2dPoint(d * pl.xaxis, d * pl.yaxis);
}

double area2d(const std::vector<ON_2dPoint>& poly)
{
    double a = 0;
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % poly.size()];
        a += p.x * q.y - q.x * p.y;
    }
    return 0.5 * a;
}

// Crossing-number test (no tolerance).
bool insidePoly(const std::vector<ON_2dPoint>& poly, const ON_2dPoint& p)
{
    bool in = false;
    for (size_t i = 0, j = poly.size() - 1; i < poly.size(); j = i++) {
        const ON_2dPoint& a = poly[i];
        const ON_2dPoint& b = poly[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) in = !in;
    }
    return in;
}

double segDistance2d(const ON_2dPoint& p, const ON_2dPoint& a, const ON_2dPoint& b)
{
    const ON_2dVector d = b - a;
    const double l2 = d * d;
    double t = l2 > 0 ? ((p - a) * d) / l2 : 0;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * d);
}

double segDistance(const ON_3dPoint& p, const ON_3dPoint& a, const ON_3dPoint& b, double* tOut = nullptr)
{
    const ON_3dVector d = b - a;
    const double l2 = d * d;
    double t = l2 > 0 ? ((p - a) * d) / l2 : 0;
    if (tOut) *tOut = t;
    t = std::clamp(t, 0.0, 1.0);
    return p.DistanceTo(a + t * d);
}

std::string joinInts(const std::vector<int>& v)
{
    std::string s;
    for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + std::to_string(v[i]);
    return s;
}

std::vector<int> splitInts(const std::string& s)
{
    std::vector<int> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ','))
        if (!item.empty()) out.push_back(std::atoi(item.c_str()));
    return out;
}

// The mark's fields: "v1;w=2;soft=1,4;hidden=;arc=3:0,5:0;warc=0:1".
std::map<std::string, std::string> parseMark(const std::string& s)
{
    std::map<std::string, std::string> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ';')) {
        const auto eq = item.find('=');
        if (eq == std::string::npos) out[item] = "";
        else out[item.substr(0, eq)] = item.substr(eq + 1);
    }
    return out;
}

std::vector<std::pair<int, int>> splitPairs(const std::string& s)
{
    std::vector<std::pair<int, int>> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        const auto c = item.find(':');
        if (c == std::string::npos) continue;
        out.emplace_back(std::atoi(item.substr(0, c).c_str()), std::atoi(item.substr(c + 1).c_str()));
    }
    return out;
}

std::string utf8(const ON_wString& w)
{
    const ON_String s(w);
    return std::string(s.Array() ? s.Array() : "");
}

}  // namespace

SketchModel::SketchModel(double tol, double angleTol) : m_tol(tol > 0 ? tol : 0.001), m_angleTol(angleTol) {}

// ---------------------------------------------------------------- reading

int SketchModel::vertexCount() const
{
    return int(std::count_if(m_v.begin(), m_v.end(), [](const Vertex& v) { return v.alive; }));
}
int SketchModel::edgeCount() const
{
    return int(std::count_if(m_e.begin(), m_e.end(), [](const Edge& e) { return e.alive; }));
}
int SketchModel::faceCount() const
{
    return int(std::count_if(m_f.begin(), m_f.end(), [](const Face& f) { return f.alive; }));
}
int SketchModel::looseEdgeCount() const
{
    int n = 0;
    for (int e = 0; e < int(m_e.size()); ++e)
        if (m_e[size_t(e)].alive && facesOfEdge(e).empty()) ++n;
    return n;
}

int SketchModel::findVertex(const ON_3dPoint& p) const
{
    int best = -1;
    double bd = m_tol;
    for (int i = 0; i < int(m_v.size()); ++i) {
        if (!m_v[size_t(i)].alive) continue;
        const double d = m_v[size_t(i)].p.DistanceTo(p);
        if (d <= bd) bd = d, best = i;
    }
    return best;
}

int SketchModel::findEdge(int a, int b) const
{
    for (int i = 0; i < int(m_e.size()); ++i) {
        const Edge& e = m_e[size_t(i)];
        if (e.alive && ((e.v[0] == a && e.v[1] == b) || (e.v[0] == b && e.v[1] == a))) return i;
    }
    return -1;
}

std::vector<int> SketchModel::edgesAt(int v) const
{
    std::vector<int> out;
    for (int i = 0; i < int(m_e.size()); ++i)
        if (m_e[size_t(i)].alive && (m_e[size_t(i)].v[0] == v || m_e[size_t(i)].v[1] == v)) out.push_back(i);
    return out;
}

bool SketchModel::loopHasEdge(const std::vector<int>& loop, int a, int b) const
{
    for (size_t i = 0; i < loop.size(); ++i) {
        const int x = loop[i], y = loop[(i + 1) % loop.size()];
        if ((x == a && y == b) || (x == b && y == a)) return true;
    }
    return false;
}

std::vector<int> SketchModel::facesOfEdge(int e) const
{
    std::vector<int> out;
    if (e < 0 || e >= int(m_e.size()) || !m_e[size_t(e)].alive) return out;
    const int a = m_e[size_t(e)].v[0], b = m_e[size_t(e)].v[1];
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive) continue;
        for (const auto& loop : faceLoops(f))
            if (loopHasEdge(loop, a, b)) {
                out.push_back(f);
                break;
            }
    }
    return out;
}

std::vector<int> SketchModel::facesAt(int v) const
{
    std::vector<int> out;
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive) continue;
        for (const auto& loop : faceLoops(f))
            if (std::find(loop.begin(), loop.end(), v) != loop.end()) {
                out.push_back(f);
                break;
            }
    }
    return out;
}

std::vector<std::vector<int>> SketchModel::faceLoops(int f) const
{
    std::vector<std::vector<int>> out;
    const Face& F = m_f[size_t(f)];
    out.push_back(F.outer);
    for (const auto& h : F.holes) out.push_back(h);
    return out;
}

ON_Plane SketchModel::facePlane(int f) const
{
    const Face& F = m_f[size_t(f)];
    ON_Plane pl(F.outer.empty() ? ON_3dPoint::Origin : point(F.outer[0]), F.normal);
    // Its x axis along the first edge (so plane coordinates follow the face).
    if (F.outer.size() > 1) {
        ON_3dVector x = point(F.outer[1]) - point(F.outer[0]);
        x = x - (x * F.normal) * F.normal;
        if (x.Unitize()) {
            pl.xaxis = x;
            pl.yaxis = ON_CrossProduct(F.normal, x);
            pl.yaxis.Unitize();
            pl.zaxis = F.normal;
            pl.UpdateEquation();
        }
    }
    return pl;
}

double SketchModel::loopArea(const std::vector<int>& loop, const ON_3dVector& n) const
{
    std::vector<ON_3dPoint> pts;
    for (int v : loop) pts.push_back(point(v));
    return 0.5 * (newell(pts) * n);
}

double SketchModel::faceArea(int f) const
{
    const Face& F = m_f[size_t(f)];
    double a = std::abs(loopArea(F.outer, F.normal));
    for (const auto& h : F.holes) a -= std::abs(loopArea(h, F.normal));
    return a;
}

ON_3dPoint SketchModel::faceCenter(int f) const
{
    const Face& F = m_f[size_t(f)];
    const ON_Plane pl = facePlane(f);
    double a = 0, cx = 0, cy = 0;
    std::vector<ON_2dPoint> poly;
    for (int v : F.outer) poly.push_back(uv(pl, point(v)));
    for (size_t i = 0; i < poly.size(); ++i) {
        const ON_2dPoint& p = poly[i];
        const ON_2dPoint& q = poly[(i + 1) % poly.size()];
        const double c = p.x * q.y - q.x * p.y;
        a += c;
        cx += (p.x + q.x) * c;
        cy += (p.y + q.y) * c;
    }
    if (std::abs(a) < 1e-300) return pl.origin;
    return pl.PointAt(cx / (3 * a), cy / (3 * a));
}

bool SketchModel::pointInFace(int f, const ON_3dPoint& p) const
{
    if (f < 0 || f >= int(m_f.size()) || !m_f[size_t(f)].alive) return false;
    const ON_Plane pl = facePlane(f);
    const ON_2dPoint q = uv(pl, p);
    bool first = true;
    for (const auto& loop : faceLoops(f)) {
        std::vector<ON_2dPoint> poly;
        for (int v : loop) poly.push_back(uv(pl, point(v)));
        for (size_t i = 0; i < poly.size(); ++i)
            if (segDistance2d(q, poly[i], poly[(i + 1) % poly.size()]) <= m_tol) return true;  // on its boundary
        const bool in = insidePoly(poly, q);
        if (first && !in) return false;
        if (!first && in) return false;  // in a hole
        first = false;
    }
    return true;
}

int SketchModel::faceAt(const ON_3dPoint& p) const
{
    for (int f = 0; f < int(m_f.size()); ++f) {
        if (!m_f[size_t(f)].alive) continue;
        const ON_Plane pl = facePlane(f);
        if (std::abs(pl.DistanceTo(p)) > m_tol) continue;
        if (pointInFace(f, p)) return f;
    }
    return -1;
}

bool SketchModel::onPlane(const ON_3dPoint& p, const ON_Plane& pl) const { return std::abs(pl.DistanceTo(p)) <= m_tol; }

bool SketchModel::samePlane(const ON_Plane& a, const ON_Plane& b) const
{
    return std::abs(a.zaxis * b.zaxis) >= std::cos(m_angleTol) && onPlane(b.origin, a);
}

bool SketchModel::edgeOnPlane(int e, const ON_Plane& pl) const
{
    const Edge& E = m_e[size_t(e)];
    return onPlane(point(E.v[0]), pl) && onPlane(point(E.v[1]), pl);
}

bool SketchModel::coplanar(int f, int g) const { return samePlane(facePlane(f), facePlane(g)); }

ON_BoundingBox SketchModel::boundingBox() const
{
    ON_BoundingBox bb;
    for (const Vertex& v : m_v)
        if (v.alive) bb.Set(v.p, bb.IsValid());
    return bb;
}

// ---------------------------------------------------------------- building blocks

int SketchModel::newVertex(const ON_3dPoint& p)
{
    m_v.push_back({p, true});
    return int(m_v.size()) - 1;
}

int SketchModel::newEdgeRaw(int a, int b, int curve)
{
    Edge e;
    e.v[0] = a;
    e.v[1] = b;
    e.curve = curve;
    m_e.push_back(e);
    return int(m_e.size()) - 1;
}

int SketchModel::newFace(Face f)
{
    orientFace(f);
    // Every side of it is an edge.
    for (const auto* loop : [&] {
             std::vector<const std::vector<int>*> l{&f.outer};
             for (const auto& h : f.holes) l.push_back(&h);
             return l;
         }())
        for (size_t i = 0; i < loop->size(); ++i) {
            const int a = (*loop)[i], b = (*loop)[(i + 1) % loop->size()];
            if (findEdge(a, b) < 0) newEdgeRaw(a, b);
        }
    m_f.push_back(std::move(f));
    return int(m_f.size()) - 1;
}

void SketchModel::orientFace(Face& f) const
{
    f.normal.Unitize();
    if (loopArea(f.outer, f.normal) < 0) std::reverse(f.outer.begin(), f.outer.end());
    for (auto& h : f.holes)
        if (loopArea(h, f.normal) > 0) std::reverse(h.begin(), h.end());
}

int SketchModel::newCurveId() { return m_nextCurve++; }

void SketchModel::insertInLoops(int a, int b, int w)
{
    for (Face& F : m_f) {
        if (!F.alive) continue;
        auto fix = [&](std::vector<int>& loop) {
            for (size_t i = 0; i < loop.size(); ++i) {
                const int x = loop[i], y = loop[(i + 1) % loop.size()];
                if ((x == a && y == b) || (x == b && y == a)) {
                    loop.insert(loop.begin() + std::ptrdiff_t(i + 1), w);
                    ++i;
                }
            }
        };
        fix(F.outer);
        for (auto& h : F.holes) fix(h);
    }
}

int SketchModel::splitEdge(int e, const ON_3dPoint& p)
{
    const Edge E = m_e[size_t(e)];
    const ON_3dPoint a = point(E.v[0]), b = point(E.v[1]);
    double t = 0;
    segDistance(p, a, b, &t);
    const int w = newVertex(a + std::clamp(t, 0.0, 1.0) * (b - a));
    m_e[size_t(e)].v[1] = w;
    const int ne = newEdgeRaw(w, E.v[1], E.curve);
    m_e[size_t(ne)].soft = E.soft;
    m_e[size_t(ne)].hidden = E.hidden;
    insertInLoops(E.v[0], E.v[1], w);
    return w;
}

int SketchModel::addVertex(const ON_3dPoint& p)
{
    if (const int v = findVertex(p); v >= 0) return v;
    for (int e = 0; e < int(m_e.size()); ++e) {
        const Edge& E = m_e[size_t(e)];
        if (!E.alive) continue;
        const ON_3dPoint a = point(E.v[0]), b = point(E.v[1]);
        double t = 0;
        if (segDistance(p, a, b, &t) <= m_tol && p.DistanceTo(a) > m_tol && p.DistanceTo(b) > m_tol) return splitEdge(e, p);
    }
    return newVertex(p);
}

// ---------------------------------------------------------------- drawing

std::vector<int> SketchModel::addEdge(const ON_3dPoint& a, const ON_3dPoint& b, int curve)
{
    return addPolyline({a, b}, false, curve);
}

std::vector<int> SketchModel::addPolyline(const std::vector<ON_3dPoint>& pts, bool closed, int curve)
{
    std::vector<int> made;
    const size_t n = pts.size();
    for (size_t i = 0; i + (closed ? 0 : 1) < n && n > 1; ++i) {
        const ON_3dPoint pa = pts[i], pb = pts[(i + 1) % n];
        const int va = addVertex(pa);
        const int vb = addVertex(pb);
        if (va == vb) continue;
        const ON_3dPoint A = point(va), B = point(vb);
        const ON_3dVector d = B - A;
        const double L2 = d * d;
        std::vector<std::pair<double, int>> on{{0.0, va}, {1.0, vb}};
        // Points lying on it.
        for (int w = 0; w < int(m_v.size()); ++w) {
            if (!m_v[size_t(w)].alive || w == va || w == vb) continue;
            double t = 0;
            if (segDistance(point(w), A, B, &t) <= m_tol && t > 0 && t < 1) on.emplace_back(t, w);
        }
        // Edges it crosses (not those running along it: their ends are on it, or it ends on them).
        const int count = int(m_e.size());
        for (int e = 0; e < count; ++e) {
            const Edge E = m_e[size_t(e)];
            if (!E.alive || E.v[0] == va || E.v[0] == vb || E.v[1] == va || E.v[1] == vb) continue;
            const ON_3dPoint C = point(E.v[0]), D = point(E.v[1]);
            const ON_3dVector d2 = D - C, r = A - C;
            const double aa = d * d, ee = d2 * d2, bb = d * d2, cc = d * r, ff = d2 * r;
            const double denom = aa * ee - bb * bb;
            if (denom <= 1e-12 * aa * ee) continue;  // parallel
            const double s = (bb * ff - cc * ee) / denom, u = (aa * ff - bb * cc) / denom;
            const double ls = std::sqrt(aa), lu = std::sqrt(ee);
            if (s * ls <= m_tol || (1 - s) * ls <= m_tol || u * lu <= m_tol || (1 - u) * lu <= m_tol) continue;
            const ON_3dPoint P = A + s * d, Q = C + u * d2;
            if (P.DistanceTo(Q) > m_tol) continue;
            int w = findVertex(Q);
            if (w < 0) w = splitEdge(e, Q);
            on.emplace_back(s, w);
        }
        std::sort(on.begin(), on.end());
        for (size_t k = 0; k + 1 < on.size(); ++k) {
            const int x = on[k].second, y = on[k + 1].second;
            if (x == y || findEdge(x, y) >= 0) continue;
            made.push_back(newEdgeRaw(x, y, curve));
        }
        (void)L2;
    }
    if (!made.empty()) updateFaces(made);
    return made;
}

void SketchModel::updateFaces(const std::vector<int>& newEdges)
{
    std::vector<ON_Plane> planes;
    auto addPlane = [&](const ON_Plane& pl) {
        for (const ON_Plane& q : planes)
            if (samePlane(q, pl)) return;
        planes.push_back(pl);
    };
    for (int e : newEdges) {
        if (!m_e[size_t(e)].alive) continue;
        for (int f = 0; f < int(m_f.size()); ++f)
            if (m_f[size_t(f)].alive && edgeOnPlane(e, facePlane(f))) addPlane(facePlane(f));
        const int a = m_e[size_t(e)].v[0], b = m_e[size_t(e)].v[1];
        ON_3dVector d = point(b) - point(a);
        d.Unitize();
        for (int x : {a, b})
            for (int g : edgesAt(x)) {
                if (g == e) continue;
                const int y = m_e[size_t(g)].v[0] == x ? m_e[size_t(g)].v[1] : m_e[size_t(g)].v[0];
                ON_3dVector d2 = point(y) - point(x);
                d2.Unitize();
                ON_3dVector n = ON_CrossProduct(d, d2);
                if (n.Length() < std::sin(m_angleTol)) continue;  // in line
                n.Unitize();
                addPlane(ON_Plane(point(a), n));
            }
    }
    for (const ON_Plane& pl : planes) rebuildPlane(pl, newEdges);
}

void SketchModel::rebuildPlane(const ON_Plane& plane, const std::vector<int>& newEdges)
{
    const ON_3dVector n = plane.zaxis;
    // The edges in the plane, and the faces there now.
    std::vector<int> ep;
    for (int e = 0; e < int(m_e.size()); ++e)
        if (m_e[size_t(e)].alive && edgeOnPlane(e, plane)) ep.push_back(e);
    std::vector<int> oldFaces;
    for (int f = 0; f < int(m_f.size()); ++f)
        if (m_f[size_t(f)].alive && samePlane(facePlane(f), plane)) oldFaces.push_back(f);
    if (ep.empty()) return;

    // Edges on cycles only: bridges (and the trees hanging off) bound no area.
    std::map<int, std::vector<std::pair<int, int>>> adj;  // vertex -> (neighbour, edge)
    for (int e : ep) {
        adj[m_e[size_t(e)].v[0]].emplace_back(m_e[size_t(e)].v[1], e);
        adj[m_e[size_t(e)].v[1]].emplace_back(m_e[size_t(e)].v[0], e);
    }
    std::set<int> bridges;
    {
        std::map<int, int> disc, low;
        int time = 0;
        std::function<void(int, int)> dfs = [&](int u, int parentEdge) {
            disc[u] = low[u] = ++time;
            for (auto [w, e] : adj[u]) {
                if (e == parentEdge) continue;
                if (!disc.count(w)) {
                    dfs(w, e);
                    low[u] = std::min(low[u], low[w]);
                    if (low[w] > disc[u]) bridges.insert(e);
                } else {
                    low[u] = std::min(low[u], disc[w]);
                }
            }
        };
        for (auto& [v, _] : adj)
            if (!disc.count(v)) dfs(v, -1);
    }
    std::map<int, std::vector<int>> around;  // vertex -> neighbours on cycles, counterclockwise
    std::map<int, ON_2dPoint> at;
    for (int e : ep) {
        if (bridges.count(e)) continue;
        const int a = m_e[size_t(e)].v[0], b = m_e[size_t(e)].v[1];
        around[a].push_back(b);
        around[b].push_back(a);
        at[a] = uv(plane, point(a));
        at[b] = uv(plane, point(b));
    }
    for (auto& [v, nb] : around) {
        const ON_2dPoint c = at[v];
        std::sort(nb.begin(), nb.end(), [&](int p, int q) {
            return std::atan2(at[p].y - c.y, at[p].x - c.x) < std::atan2(at[q].y - c.y, at[q].x - c.x);
        });
    }
    // Connected pieces (a hole belongs to a region of another piece).
    std::map<int, int> parent;
    std::function<int(int)> root = [&](int v) { return parent[v] == v ? v : parent[v] = root(parent[v]); };
    for (auto& [v, _] : around) parent[v] = v;
    for (auto& [v, nb] : around)
        for (int w : nb) parent[root(v)] = root(w);

    // Walk every directed side keeping the area on its left: counterclockwise walks bound regions, clockwise ones are
    // the outsides of pieces.
    struct Cycle {
        std::vector<int> verts;
        std::vector<ON_2dPoint> poly;
        double area = 0;
        int piece = 0;
        std::vector<int> holes;  // indices of clockwise cycles inside
    };
    std::vector<Cycle> cycles;
    std::set<std::pair<int, int>> used;
    for (auto& [v0, nb0] : around)
        for (int w0 : nb0) {
            if (used.count({v0, w0})) continue;
            Cycle c;
            int u = v0, v = w0;
            for (int guard = 0; guard < 1000000; ++guard) {
                used.insert({u, v});
                c.verts.push_back(u);
                const auto& nb = around[v];
                const int k = int(std::find(nb.begin(), nb.end(), u) - nb.begin());
                const int w = nb[size_t((k - 1 + int(nb.size())) % int(nb.size()))];
                u = v;
                v = w;
                if (u == v0 && v == w0) break;
            }
            for (int x : c.verts) c.poly.push_back(at[x]);
            c.area = area2d(c.poly);
            c.piece = root(v0);
            cycles.push_back(std::move(c));
        }
    // A point just left of a cycle's longest side (inside a region, outside a piece).
    auto leftOf = [&](const Cycle& c) {
        size_t best = 0;
        double bl = -1;
        for (size_t i = 0; i < c.poly.size(); ++i) {
            const double l = c.poly[i].DistanceTo(c.poly[(i + 1) % c.poly.size()]);
            if (l > bl) bl = l, best = i;
        }
        const ON_2dPoint a = c.poly[best], b = c.poly[(best + 1) % c.poly.size()];
        ON_2dVector d = b - a;
        const double l = d.Length();
        if (l <= 0) return a;
        d = d / l;
        const ON_2dVector left(-d.y, d.x);
        return ON_2dPoint(0.5 * (a.x + b.x) + left.x * l * 1e-4, 0.5 * (a.y + b.y) + left.y * l * 1e-4);
    };
    const double tiny = m_tol * m_tol;
    for (size_t h = 0; h < cycles.size(); ++h) {
        if (cycles[h].area >= -tiny) continue;
        const ON_2dPoint q = leftOf(cycles[h]);
        int best = -1;
        for (size_t c = 0; c < cycles.size(); ++c) {
            if (cycles[c].area <= tiny || cycles[c].piece == cycles[h].piece) continue;
            if (!insidePoly(cycles[c].poly, q)) continue;
            if (best < 0 || cycles[c].area < cycles[size_t(best)].area) best = int(c);
        }
        if (best >= 0) cycles[size_t(best)].holes.push_back(int(h));
    }
    // Old faces as plane polygons, to tell which regions they covered.
    struct OldFace {
        std::vector<std::vector<ON_2dPoint>> loops;
        ON_3dVector normal;
        ON_Color color;
    };
    std::vector<OldFace> olds;
    for (int f : oldFaces) {
        OldFace o{{}, m_f[size_t(f)].normal, m_f[size_t(f)].color};
        for (const auto& loop : faceLoops(f)) {
            std::vector<ON_2dPoint> poly;
            for (int v : loop) poly.push_back(uv(plane, point(v)));
            o.loops.push_back(std::move(poly));
        }
        olds.push_back(std::move(o));
    }
    std::set<std::pair<int, int>> fresh;
    for (int e : newEdges)
        if (e >= 0 && e < int(m_e.size())) fresh.insert(std::minmax(m_e[size_t(e)].v[0], m_e[size_t(e)].v[1]));
    std::vector<Face> made;
    for (const Cycle& c : cycles) {
        if (c.area <= tiny) continue;
        const ON_2dPoint q = leftOf(c);
        const OldFace* cover = nullptr;
        for (const OldFace& o : olds) {
            if (!insidePoly(o.loops[0], q)) continue;
            bool inHole = false;
            for (size_t k = 1; k < o.loops.size() && !inHole; ++k) inHole = insidePoly(o.loops[k], q);
            if (!inHole) {
                cover = &o;
                break;
            }
        }
        bool touchesNew = false;
        for (size_t i = 0; i < c.verts.size() && !touchesNew; ++i)
            touchesNew = fresh.count(std::minmax(c.verts[i], c.verts[(i + 1) % c.verts.size()])) > 0;
        if (!cover && !touchesNew) continue;
        Face f;
        f.outer = c.verts;
        for (int h : c.holes) f.holes.push_back(cycles[size_t(h)].verts);
        if (cover) {
            f.normal = cover->normal;
            f.color = cover->color;
        } else {
            f.normal = defaultNormal(c.verts, n);
        }
        made.push_back(std::move(f));
    }
    for (int f : oldFaces) m_f[size_t(f)].alive = false;
    for (Face& f : made) newFace(std::move(f));
}

ON_3dVector SketchModel::defaultNormal(const std::vector<int>& outer, const ON_3dVector& nIn) const
{
    ON_3dVector n = nIn;
    n.Unitize();
    // Turned as a neighbouring face across a shared edge would have it (a closed box stays outward).
    std::vector<int> loop = outer;
    if (loopArea(loop, n) < 0) std::reverse(loop.begin(), loop.end());
    for (size_t i = 0; i < loop.size(); ++i) {
        const int a = loop[i], b = loop[(i + 1) % loop.size()];
        for (int f = 0; f < int(m_f.size()); ++f) {
            if (!m_f[size_t(f)].alive) continue;
            if (std::abs(m_f[size_t(f)].normal * n) >= std::cos(m_angleTol)) continue;  // coplanar: says nothing
            for (const auto& l : faceLoops(f))
                for (size_t k = 0; k < l.size(); ++k) {
                    const int x = l[k], y = l[(k + 1) % l.size()];
                    if (x == a && y == b) return -n;  // same way round: this face must turn over
                    if (x == b && y == a) return n;
                }
        }
    }
    // Lying flat: up. Standing: away from the rest of the model, else towards the front (-y) or +x.
    if (std::abs(n.z) > std::sin(m_angleTol)) return n.z > 0 ? n : -n;
    ON_3dPoint all(0, 0, 0), mine(0, 0, 0);
    int k = 0;
    for (const Vertex& v : m_v)
        if (v.alive) all += v.p, ++k;
    for (int v : outer) mine += point(v);
    if (k > 0 && !outer.empty()) {
        all = all / double(k);
        mine = mine / double(outer.size());
        const double s = (mine - all) * n;
        if (std::abs(s) > m_tol) return s > 0 ? n : -n;
    }
    if (std::abs(n.y) > std::abs(n.x)) return n.y < 0 ? n : -n;
    return n.x > 0 ? n : -n;
}

// ---------------------------------------------------------------- erasing

void SketchModel::killEdge(int e) { m_e[size_t(e)].alive = false; }

void SketchModel::healVertex(int v)
{
    if (v < 0 || !m_v[size_t(v)].alive) return;
    const std::vector<int> es = edgesAt(v);
    if (es.empty()) {
        if (facesAt(v).empty()) m_v[size_t(v)].alive = false;
        return;
    }
    if (es.size() != 2) return;
    Edge& e1 = m_e[size_t(es[0])];
    Edge& e2 = m_e[size_t(es[1])];
    if (e1.soft != e2.soft || e1.hidden != e2.hidden || e1.curve != e2.curve) return;
    const int x = e1.v[0] == v ? e1.v[1] : e1.v[0];
    const int y = e2.v[0] == v ? e2.v[1] : e2.v[0];
    if (x == y || findEdge(x, y) >= 0) return;
    double t = 0;
    if (segDistance(point(v), point(x), point(y), &t) > m_tol || t <= 0 || t >= 1) return;
    e1.v[0] = x;
    e1.v[1] = y;
    e2.alive = false;
    for (Face& F : m_f) {
        if (!F.alive) continue;
        auto drop = [&](std::vector<int>& loop) { loop.erase(std::remove(loop.begin(), loop.end(), v), loop.end()); };
        drop(F.outer);
        for (auto& h : F.holes) drop(h);
    }
    m_v[size_t(v)].alive = false;
}

bool SketchModel::deleteEdge(int e)
{
    if (e < 0 || e >= int(m_e.size()) || !m_e[size_t(e)].alive) return false;
    const int a = m_e[size_t(e)].v[0], b = m_e[size_t(e)].v[1];
    const std::vector<int> fs = facesOfEdge(e);
    if (fs.size() == 2 && coplanar(fs[0], fs[1])) {
        const ON_Plane pl = facePlane(fs[0]);
        killEdge(e);
        rebuildPlane(pl, {});
    } else {
        for (int f : fs) m_f[size_t(f)].alive = false;
        killEdge(e);
    }
    healVertex(a);
    healVertex(b);
    return true;
}

bool SketchModel::deleteFace(int f)
{
    if (f < 0 || f >= int(m_f.size()) || !m_f[size_t(f)].alive) return false;
    m_f[size_t(f)].alive = false;
    return true;
}

// ---------------------------------------------------------------- push / pull

double SketchModel::throughDistance(int f) const
{
    if (f < 0 || f >= int(m_f.size()) || !m_f[size_t(f)].alive) return 0;
    const Face& F = m_f[size_t(f)];
    const ON_3dVector n = F.normal;
    // A point inside the face: just inside its longest outer side.
    const ON_Plane pl = facePlane(f);
    size_t best = 0;
    double bl = -1;
    for (size_t i = 0; i < F.outer.size(); ++i) {
        const double l = point(F.outer[i]).DistanceTo(point(F.outer[(i + 1) % F.outer.size()]));
        if (l > bl) bl = l, best = i;
    }
    const ON_3dPoint a = point(F.outer[best]), b = point(F.outer[(best + 1) % F.outer.size()]);
    ON_3dVector in = ON_CrossProduct(n, b - a);
    in.Unitize();
    std::vector<ON_3dPoint> probes{0.5 * (a + b) + in * (bl * 1e-3), faceCenter(f)};
    double out = 0;
    (void)pl;
    for (const ON_3dPoint& c : probes) {
        if (!pointInFace(f, c)) continue;
        double nearest = 0;
        for (int g = 0; g < int(m_f.size()); ++g) {
            if (g == f || !m_f[size_t(g)].alive) continue;
            const Face& G = m_f[size_t(g)];
            if (G.normal * n > -std::cos(m_angleTol)) continue;  // facing the other way: the far side
            const ON_Plane gp = facePlane(g);
            const double depth = -((gp.origin - c) * n);  // how far behind it lies, along -n
            if (depth <= m_tol) continue;
            if (!pointInFace(g, c - depth * n)) continue;
            if (nearest == 0 || depth < nearest) nearest = depth;
        }
        if (nearest > 0) {
            out = nearest;
            break;
        }
    }
    return out;
}

void SketchModel::mergeVertex(int from, int into)
{
    if (from == into) return;
    for (int e = 0; e < int(m_e.size()); ++e) {
        Edge& E = m_e[size_t(e)];
        if (!E.alive) continue;
        for (int& x : E.v)
            if (x == from) x = into;
        if (E.v[0] == E.v[1]) {
            E.alive = false;
            continue;
        }
    }
    // Doubled edges: one kept.
    for (int e = 0; e < int(m_e.size()); ++e) {
        if (!m_e[size_t(e)].alive) continue;
        for (int g = e + 1; g < int(m_e.size()); ++g) {
            if (!m_e[size_t(g)].alive) continue;
            if (std::minmax(m_e[size_t(e)].v[0], m_e[size_t(e)].v[1]) == std::minmax(m_e[size_t(g)].v[0], m_e[size_t(g)].v[1]))
                m_e[size_t(g)].alive = false;
        }
    }
    for (Face& F : m_f) {
        if (!F.alive) continue;
        auto fix = [&](std::vector<int>& loop) {
            for (int& x : loop)
                if (x == from) x = into;
            std::vector<int> out;
            for (int x : loop)
                if (out.empty() || out.back() != x) out.push_back(x);
            while (out.size() > 1 && out.front() == out.back()) out.pop_back();
            loop = std::move(out);
        };
        fix(F.outer);
        for (auto& h : F.holes) fix(h);
    }
    m_v[size_t(from)].alive = false;
}

void SketchModel::cleanDegenerate()
{
    const double tiny = m_tol * m_tol;
    for (Face& F : m_f) {
        if (!F.alive) continue;
        // A loop gone along and back (a, b, a) is no area.
        auto flat = [&](const std::vector<int>& loop) {
            return loop.size() < 3 || std::abs(loopArea(loop, F.normal)) <= tiny;
        };
        if (flat(F.outer)) {
            F.alive = false;
            continue;
        }
        F.holes.erase(std::remove_if(F.holes.begin(), F.holes.end(), flat), F.holes.end());
    }
}

void SketchModel::dropUnused(const std::vector<int>& edgesWithFacesBefore)
{
    std::set<int> ends;
    for (int e : edgesWithFacesBefore) {
        if (!m_e[size_t(e)].alive || !facesOfEdge(e).empty()) continue;
        m_e[size_t(e)].alive = false;
        ends.insert(m_e[size_t(e)].v[0]);
        ends.insert(m_e[size_t(e)].v[1]);
    }
    for (int v : ends)
        if (m_v[size_t(v)].alive && edgesAt(v).empty() && facesAt(v).empty()) m_v[size_t(v)].alive = false;
}

void SketchModel::mergeCoincident(int f)
{
    if (f < 0 || !m_f[size_t(f)].alive) return;
    // Its points landing on others are one with them.
    std::set<int> mine;
    for (const auto& loop : faceLoops(f))
        for (int v : loop) mine.insert(v);
    for (int v : mine) {
        if (!m_v[size_t(v)].alive) continue;
        for (int w = 0; w < int(m_v.size()); ++w)
            if (w != v && m_v[size_t(w)].alive && m_v[size_t(w)].p.DistanceTo(m_v[size_t(v)].p) <= m_tol) {
                mergeVertex(v, w);
                break;
            }
    }
    cleanDegenerate();
    if (!m_f[size_t(f)].alive) return;
    // A face lying on it facing the other way: no thickness between, both go where they overlap.
    const ON_Plane pl = facePlane(f);
    for (int g = 0; g < int(m_f.size()); ++g) {
        if (g == f || !m_f[size_t(g)].alive || !m_f[size_t(f)].alive) continue;
        if (!samePlane(pl, facePlane(g)) || m_f[size_t(g)].normal * m_f[size_t(f)].normal > 0) continue;
        Face& F = m_f[size_t(f)];
        Face& G = m_f[size_t(g)];
        std::set<int> fo(F.outer.begin(), F.outer.end()), go(G.outer.begin(), G.outer.end());
        auto allIn = [&](const std::vector<int>& loop, int face) {
            for (int v : loop)
                if (!pointInFace(face, point(v))) return false;
            return true;
        };
        if (fo == go && F.holes.empty() && G.holes.empty()) {
            F.alive = G.alive = false;
            return;
        }
        if (allIn(F.outer, g)) {
            // A hole through G; F's own holes stay G.
            std::vector<std::vector<int>> rest = F.holes;
            G.holes.push_back(F.outer);
            const ON_3dVector gn = G.normal;
            const ON_Color gc = G.color;
            orientFace(G);
            F.alive = false;
            for (auto& h : rest) {
                Face nf;
                nf.outer = h;
                nf.normal = gn;
                nf.color = gc;
                newFace(std::move(nf));
            }
            return;
        }
        if (allIn(G.outer, f)) {
            std::vector<std::vector<int>> rest = G.holes;
            F.holes.push_back(G.outer);
            const ON_3dVector fn = F.normal;
            const ON_Color fc = F.color;
            orientFace(F);
            G.alive = false;
            for (auto& h : rest) {
                Face nf;
                nf.outer = h;
                nf.normal = fn;
                nf.color = fc;
                newFace(std::move(nf));
            }
        }
    }
    // A face beside it in its plane facing the same way, sharing edges: merged across them.
    if (!m_f[size_t(f)].alive) return;
    std::vector<std::pair<int, int>> shared;
    for (const auto& loop : faceLoops(f))
        for (size_t i = 0; i < loop.size(); ++i) shared.emplace_back(loop[i], loop[(i + 1) % loop.size()]);
    for (auto [a, b] : shared) {
        const int e = findEdge(a, b);
        if (e < 0) continue;
        const auto fs = facesOfEdge(e);
        if (fs.size() == 2 && coplanar(fs[0], fs[1]) && m_f[size_t(fs[0])].normal * m_f[size_t(fs[1])].normal > 0) deleteEdge(e);
    }
}

SketchModel::PushPullResult SketchModel::pushPull(int f, double distance, bool keepStart)
{
    PushPullResult r;
    if (f < 0 || f >= int(m_f.size()) || !m_f[size_t(f)].alive) {
        r.why = "No such face.";
        return r;
    }
    if (std::abs(distance) <= m_tol) {
        r.why = "The distance is zero.";
        return r;
    }
    double d = distance;
    // In no further than the far side: there it is through.
    if (d < 0) {
        const double t = throughDistance(f);
        if (t > 0 && -d >= t - m_tol) {
            d = -t;
            r.through = true;
        }
    }
    // On a closed solid: the swept prism added or taken away, faces cut where they cross (SK-PUSH); with Ctrl too, the
    // face's old edges kept as a ring (card 75F, F18: Ctrl took the old way and did not cut the faces it passed through).
    if (solidPushPull(f, d, r, keepStart)) return r;
    const ON_3dVector n = m_f[size_t(f)].normal;
    const ON_3dVector offset = d * n;
    const double sinTol = std::sin(m_angleTol);
    std::vector<int> hadFaces;
    for (int e = 0; e < int(m_e.size()); ++e)
        if (m_e[size_t(e)].alive && !facesOfEdge(e).empty()) hadFaces.push_back(e);

    const std::vector<std::vector<int>> loops = faceLoops(f);
    // Free: an edge of it no other face uses (a face on its own: it makes a block and stays as its back).
    bool free = false;
    for (const auto& loop : loops)
        for (size_t i = 0; i < loop.size() && !free; ++i) free = facesOfEdge(findEdge(loop[i], loop[(i + 1) % loop.size()])).size() == 1;
    const double wallSide = (free || d > 0) ? 1.0 : -1.0;

    std::vector<std::vector<int>> moved = loops;
    std::vector<std::pair<int, int>> startEdges;
    bool anyWall = false;
    for (size_t li = 0; li < loops.size(); ++li) {
        const auto& loop = loops[li];
        for (size_t i = 0; i < loop.size(); ++i) startEdges.emplace_back(loop[i], loop[(i + 1) % loop.size()]);
        // Stretch: every face round the loop runs along the normal (a box's sides when its top moves).
        bool stretch = !keepStart;
        for (size_t i = 0; i < loop.size() && stretch; ++i) {
            const int e = findEdge(loop[i], loop[(i + 1) % loop.size()]);
            int others = 0;
            for (int g : facesOfEdge(e))
                if (g != f) ++others;
            if (others == 0) stretch = false;
        }
        for (size_t i = 0; i < loop.size() && stretch; ++i)
            for (int g : facesAt(loop[i]))
                if (g != f && std::abs(m_f[size_t(g)].normal * n) > sinTol) stretch = false;
        if (stretch) {
            for (int v : std::set<int>(loop.begin(), loop.end())) m_v[size_t(v)].p += offset;
            continue;
        }
        anyWall = true;
        std::map<int, int> to;
        for (int v : loop)
            if (!to.count(v)) {
                const ON_3dPoint q = point(v) + offset;
                int w = findVertex(q);
                if (w < 0) w = newVertex(q);
                to[v] = w;
            }
        for (size_t i = 0; i < loop.size(); ++i) {
            const int a = loop[i], b = loop[(i + 1) % loop.size()];
            const int eab = findEdge(a, b);
            const int curve = eab >= 0 ? m_e[size_t(eab)].curve : -1;
            if (findEdge(to[a], to[b]) < 0) newEdgeRaw(to[a], to[b], curve);
            if (findEdge(a, to[a]) < 0) newEdgeRaw(a, to[a]);
            Face wall;
            wall.outer = {a, b, to[b], to[a]};
            ON_3dVector wn = ON_CrossProduct(point(b) - point(a), n);
            wn.Unitize();
            wall.normal = wallSide * wn;
            newFace(std::move(wall));
        }
        // Between two pieces of one circle the wall is smooth: no line drawn up it.
        for (size_t i = 0; i < loop.size(); ++i) {
            const int prev = loop[(i + loop.size() - 1) % loop.size()], a = loop[i], b = loop[(i + 1) % loop.size()];
            const int e1 = findEdge(prev, a), e2 = findEdge(a, b), up = findEdge(a, to[a]);
            if (e1 >= 0 && e2 >= 0 && up >= 0 && m_e[size_t(e1)].curve >= 0 && m_e[size_t(e1)].curve == m_e[size_t(e2)].curve)
                m_e[size_t(up)].soft = true;
        }
        for (int& v : moved[li]) v = to[v];
    }
    // The face where it went (turned outward when a free face goes down).
    {
        Face& F = m_f[size_t(f)];
        F.outer = moved[0];
        F.holes.assign(moved.begin() + 1, moved.end());
        if (free && d < 0) F.normal = -n;
        orientFace(F);
    }
    if (free && anyWall) {
        Face back;
        back.outer = loops[0];
        back.holes.assign(loops.begin() + 1, loops.end());
        back.normal = d > 0 ? -n : n;
        back.color = m_f[size_t(f)].color;
        newFace(std::move(back));
    }
    const ON_3dPoint where = faceCenter(f);
    mergeCoincident(f);
    // Side faces meeting faces in their plane facing the same way: merged (not with Ctrl).
    if (!keepStart)
        for (auto [a, b] : startEdges) {
            const int e = findEdge(a, b);
            if (e < 0) continue;
            const auto fs = facesOfEdge(e);
            if (fs.size() == 2 && coplanar(fs[0], fs[1]) && m_f[size_t(fs[0])].normal * m_f[size_t(fs[1])].normal > 0) deleteEdge(e);
        }
    dropUnused(hadFaces);
    r.ok = true;
    r.distance = d;
    r.face = f < int(m_f.size()) && m_f[size_t(f)].alive ? f : faceAt(where);
    if (r.through) r.face = -1;
    return r;
}

// ---------------------------------------------------------------- the whole

void SketchModel::clear()
{
    m_v.clear();
    m_e.clear();
    m_f.clear();
    m_nextCurve = 0;
}

void SketchModel::compact()
{
    std::vector<int> vmap(m_v.size(), -1);
    std::vector<Vertex> v;
    for (size_t i = 0; i < m_v.size(); ++i)
        if (m_v[i].alive) vmap[i] = int(v.size()), v.push_back(m_v[i]);
    std::vector<Edge> e;
    for (Edge E : m_e)
        if (E.alive && vmap[size_t(E.v[0])] >= 0 && vmap[size_t(E.v[1])] >= 0) {
            E.v[0] = vmap[size_t(E.v[0])];
            E.v[1] = vmap[size_t(E.v[1])];
            e.push_back(E);
        }
    std::vector<Face> f;
    for (Face F : m_f)
        if (F.alive) {
            for (int& x : F.outer) x = vmap[size_t(x)];
            for (auto& h : F.holes)
                for (int& x : h) x = vmap[size_t(x)];
            f.push_back(std::move(F));
        }
    m_v = std::move(v);
    m_e = std::move(e);
    m_f = std::move(f);
}

void SketchModel::transform(const ON_Xform& xf)
{
    for (Face& F : m_f) {
        if (!F.alive || F.outer.empty()) continue;
        const ON_3dPoint c = point(F.outer[0]);
        ON_3dPoint tip = c + F.normal, base = c;
        tip.Transform(xf);
        base.Transform(xf);
        F.normal = tip - base;  // the way it points; set from the moved points below
    }
    for (Vertex& v : m_v) v.p.Transform(xf);
    for (Face& F : m_f) {
        if (!F.alive || F.outer.empty()) continue;
        std::vector<ON_3dPoint> pts;
        for (int v : F.outer) pts.push_back(point(v));
        ON_3dVector nw = newell(pts);
        nw.Unitize();
        F.normal = nw * F.normal >= 0 ? nw : -nw;
        orientFace(F);
    }
}

void SketchModel::append(const SketchModel& other)
{
    const int vo = int(m_v.size());
    const int co = m_nextCurve;
    for (const Vertex& v : other.m_v) m_v.push_back(v);
    for (Edge e : other.m_e) {
        e.v[0] += vo;
        e.v[1] += vo;
        if (e.curve >= 0) e.curve += co;
        m_e.push_back(e);
    }
    for (Face f : other.m_f) {
        for (int& x : f.outer) x += vo;
        for (auto& h : f.holes)
            for (int& x : h) x += vo;
        m_f.push_back(std::move(f));
    }
    m_nextCurve += other.m_nextCurve;
}

// ---------------------------------------------------------------- conversion

bool SketchModel::isSketch(const ON_Geometry& g)
{
    ON_wString s;
    return g.GetUserString(kSketchKey, s) && !s.IsEmpty();
}

int SketchModel::faceForBrepFace(int brepFace) const
{
    int k = 0;
    for (int f = 0; f < int(m_f.size()); ++f)
        if (m_f[size_t(f)].alive) {
            if (k == brepFace) return f;
            ++k;
        }
    return -1;
}

std::vector<std::vector<ON_3dPoint>> SketchModel::looseChains() const
{
    std::vector<char> loose(m_e.size(), 0);
    for (int e = 0; e < int(m_e.size()); ++e) loose[size_t(e)] = m_e[size_t(e)].alive && facesOfEdge(e).empty();
    std::vector<std::vector<ON_3dPoint>> out;
    std::vector<char> used(m_e.size(), 0);
    auto next = [&](int v) {
        for (int e = 0; e < int(m_e.size()); ++e)
            if (loose[size_t(e)] && !used[size_t(e)] && (m_e[size_t(e)].v[0] == v || m_e[size_t(e)].v[1] == v)) return e;
        return -1;
    };
    for (int e0 = 0; e0 < int(m_e.size()); ++e0) {
        if (!loose[size_t(e0)] || used[size_t(e0)]) continue;
        used[size_t(e0)] = 1;
        std::vector<int> fwd{m_e[size_t(e0)].v[0], m_e[size_t(e0)].v[1]}, back;
        for (int dir = 0; dir < 2; ++dir) {
            std::vector<int>& run = dir == 0 ? fwd : back;
            int v = dir == 0 ? fwd.back() : fwd.front();
            for (int e; (e = next(v)) >= 0;) {
                used[size_t(e)] = 1;
                v = m_e[size_t(e)].v[0] == v ? m_e[size_t(e)].v[1] : m_e[size_t(e)].v[0];
                run.push_back(v);
            }
        }
        std::vector<ON_3dPoint> pts;
        for (auto it = back.rbegin(); it != back.rend(); ++it) pts.push_back(point(*it));
        for (int v : fwd) pts.push_back(point(v));
        out.push_back(std::move(pts));
    }
    return out;
}

std::unique_ptr<ON_Brep> SketchModel::toBrep(std::vector<int>* faceOfBrep, bool tidy) const
{
    if (faceOfBrep) faceOfBrep->clear();
    if (faceCount() == 0) return nullptr;
    auto b = std::make_unique<ON_Brep>();
    std::map<int, int> vmap;
    std::map<std::pair<int, int>, int> emap;  // (lower, higher vertex) -> brep edge
    auto bv = [&](int v) {
        auto it = vmap.find(v);
        if (it != vmap.end()) return it->second;
        const int i = b->NewVertex(point(v), m_tol).m_vertex_index;
        vmap[v] = i;
        return i;
    };
    auto be = [&](int a, int c) {
        const auto key = std::minmax(a, c);
        auto it = emap.find(key);
        if (it != emap.end()) return it->second;
        const int c3 = b->AddEdgeCurve(new ON_LineCurve(point(key.first), point(key.second)));
        // Both vertices made first: making one may move the vertex array.
        const int v0 = bv(key.first), v1 = bv(key.second);
        ON_BrepEdge& e = b->NewEdge(b->m_V[v0], b->m_V[v1], c3, nullptr, m_tol);
        emap[key] = e.m_edge_index;
        return e.m_edge_index;
    };
    for (int f = 0; f < int(m_f.size()); ++f) {
        const Face& F = m_f[size_t(f)];
        if (!F.alive) continue;
        const ON_Plane pl = facePlane(f);
        ON_BoundingBox box;
        for (const auto& loop : faceLoops(f))
            for (int v : loop) {
                const ON_2dPoint q = uv(pl, point(v));
                box.Set(ON_3dPoint(q.x, q.y, 0), box.IsValid());
            }
        const auto loops0 = faceLoops(f);
        // Tidy: a quad without holes is its own bilinear surface (corners = control points), untrimmed in effect.
        const bool quad = tidy && loops0.size() == 1 && loops0[0].size() == 4;
        std::map<int, ON_2dPoint> quadUv;
        int si = -1;
        if (quad) {
            auto ns = std::make_unique<ON_NurbsSurface>(3, false, 2, 2, 2, 2);
            ns->MakeClampedUniformKnotVector(0, 1.0);
            ns->MakeClampedUniformKnotVector(1, 1.0);
            const auto& q = loops0[0];
            ns->SetCV(0, 0, point(q[0]));
            ns->SetCV(1, 0, point(q[1]));
            ns->SetCV(1, 1, point(q[2]));
            ns->SetCV(0, 1, point(q[3]));
            quadUv = {{q[0], ON_2dPoint(0, 0)}, {q[1], ON_2dPoint(1, 0)}, {q[2], ON_2dPoint(1, 1)}, {q[3], ON_2dPoint(0, 1)}};
            si = b->AddSurface(ns.release());
        } else {
            auto ps = std::make_unique<ON_PlaneSurface>(pl);
            const double pad = tidy ? 0.0 : 0.01 * (box.Diagonal().Length() + 1);
            ps->SetExtents(0, ON_Interval(box.m_min.x - pad, box.m_max.x + pad), true);
            ps->SetExtents(1, ON_Interval(box.m_min.y - pad, box.m_max.y + pad), true);
            si = b->AddSurface(ps.release());
        }
        ON_BrepFace& nf = b->NewFace(si);
        nf.m_bRev = false;
        if (F.color != ON_Color::UnsetColor) nf.SetPerFaceColor(F.color);
        const int fi = nf.m_face_index;
        const auto loops = faceLoops(f);
        for (size_t li = 0; li < loops.size(); ++li) {
            ON_BrepLoop& nl = b->NewLoop(li == 0 ? ON_BrepLoop::outer : ON_BrepLoop::inner, b->m_F[fi]);
            const int nli = nl.m_loop_index;
            const auto& loop = loops[li];
            for (size_t i = 0; i < loop.size(); ++i) {
                const int a = loop[i], c = loop[(i + 1) % loop.size()];
                const int ei = be(a, c);
                const bool against = b->m_E[ei].m_vi[0] != bv(a);
                const ON_2dPoint pa = quad ? quadUv[a] : uv(pl, point(a)), pc = quad ? quadUv[c] : uv(pl, point(c));
                const int c2 = b->AddTrimCurve(new ON_LineCurve(pa, pc));
                b->NewTrim(b->m_E[ei], against, b->m_L[nli], c2);
            }
        }
        if (faceOfBrep) faceOfBrep->push_back(f);
    }
    b->SetTrimIsoFlags();
    b->SetTrimTypeFlags();
    for (int i = 0; i < b->m_T.Count(); ++i) b->m_T[i].m_tolerance[0] = b->m_T[i].m_tolerance[1] = 0;
    for (int i = 0; i < b->m_F.Count(); ++i) b->SetTrimBoundingBoxes(b->m_F[i], true);
    return b;
}

std::vector<std::unique_ptr<ON_Geometry>> SketchModel::toGeometry() const
{
    std::vector<std::unique_ptr<ON_Geometry>> out;
    // Flags of edges, by their place in the written edge list (brep edges, or the loose edges in first-seen order).
    auto flagsOf = [&](const std::vector<std::pair<int, int>>& order, const std::string& prefix) {
        std::vector<int> soft, hidden;
        std::string arc;
        for (size_t i = 0; i < order.size(); ++i) {
            const int e = findEdge(order[i].first, order[i].second);
            if (e < 0) continue;
            if (m_e[size_t(e)].soft) soft.push_back(int(i));
            if (m_e[size_t(e)].hidden) hidden.push_back(int(i));
            if (m_e[size_t(e)].curve >= 0) arc += (arc.empty() ? "" : ",") + std::to_string(i) + ":" + std::to_string(m_e[size_t(e)].curve);
        }
        std::string s;
        if (!soft.empty()) s += ";" + prefix + "soft=" + joinInts(soft);
        if (!hidden.empty()) s += ";" + prefix + "hidden=" + joinInts(hidden);
        if (!arc.empty()) s += ";" + prefix + "arc=" + arc;
        return s;
    };
    const auto chains = looseChains();
    std::vector<std::pair<int, int>> wireOrder;
    std::set<std::pair<int, int>> seen;
    for (const auto& c : chains)
        for (size_t i = 0; i + 1 < c.size(); ++i) {
            const int a = findVertex(c[i]), b = findVertex(c[i + 1]);
            if (seen.insert(std::minmax(a, b)).second) wireOrder.emplace_back(a, b);
        }
    if (auto b = toBrep()) {
        std::vector<std::pair<int, int>> edgeOrder;
        for (int i = 0; i < b->m_E.Count(); ++i)
            edgeOrder.emplace_back(findVertex(b->m_V[b->m_E[i].m_vi[0]].point), findVertex(b->m_V[b->m_E[i].m_vi[1]].point));
        for (const auto& c : chains) {
            ON_Polyline pl;
            for (const auto& p : c) pl.Append(p);
            b->AddEdgeCurve(new ON_PolylineCurve(pl));
        }
        std::string mark = "v1;w=" + std::to_string(chains.size()) + flagsOf(edgeOrder, "") + flagsOf(wireOrder, "w");
        b->SetUserString(kSketchKey, ON_wString(mark.c_str()));
        out.push_back(std::move(b));
        return out;
    }
    // No faces: one polyline per connected set of loose edges, going along each edge (there and back where it must).
    std::map<int, std::vector<std::pair<int, int>>> adj;
    for (size_t i = 0; i < wireOrder.size(); ++i) {
        adj[wireOrder[i].first].emplace_back(wireOrder[i].second, int(i));
        adj[wireOrder[i].second].emplace_back(wireOrder[i].first, int(i));
    }
    std::set<int> visitedV;
    std::vector<char> usedE(wireOrder.size(), 0);
    for (auto& [start0, _] : adj) {
        if (visitedV.count(start0)) continue;
        // The piece's vertices and edges.
        std::vector<int> stack{start0}, piece;
        std::set<int> inPiece{start0};
        while (!stack.empty()) {
            const int v = stack.back();
            stack.pop_back();
            piece.push_back(v);
            for (auto [w, e] : adj[v])
                if (inPiece.insert(w).second) stack.push_back(w);
        }
        for (int v : piece) visitedV.insert(v);
        int odd = 0, start = start0;
        for (int v : piece)
            if (adj[v].size() % 2) {
                if (odd == 0) start = v;
                ++odd;
            }
        std::vector<int> walk;
        if (odd <= 2) {
            // Hierholzer: each edge once.
            std::map<int, size_t> next;
            std::vector<int> st{start};
            while (!st.empty()) {
                const int v = st.back();
                auto& k = next[v];
                while (k < adj[v].size() && usedE[size_t(adj[v][k].second)]) ++k;
                if (k == adj[v].size()) {
                    walk.push_back(v);
                    st.pop_back();
                } else {
                    usedE[size_t(adj[v][k].second)] = 1;
                    st.push_back(adj[v][k].first);
                }
            }
        } else {
            // Depth first, back along each edge.
            std::function<void(int)> go = [&](int v) {
                for (auto [w, e] : adj[v]) {
                    if (usedE[size_t(e)]) continue;
                    usedE[size_t(e)] = 1;
                    walk.push_back(w);
                    go(w);
                    walk.push_back(v);
                }
            };
            walk.push_back(start);
            go(start);
        }
        if (walk.size() < 2) continue;
        // The edges of this piece in written order (first seen along the walk), for the flags.
        std::vector<std::pair<int, int>> order;
        std::set<std::pair<int, int>> got;
        ON_Polyline pl;
        for (size_t i = 0; i < walk.size(); ++i) {
            pl.Append(point(walk[i]));
            if (i + 1 < walk.size() && got.insert(std::minmax(walk[i], walk[i + 1])).second) order.emplace_back(walk[i], walk[i + 1]);
        }
        auto c = std::make_unique<ON_PolylineCurve>(pl);
        const std::string mark = "v1;w=0" + flagsOf(order, "w");
        c->SetUserString(kSketchKey, ON_wString(mark.c_str()));
        out.push_back(std::move(c));
    }
    return out;
}

bool SketchModel::fromGeometry(const ON_Geometry& g, bool requireMark, std::string* why)
{
    clear();
    auto fail = [&](const char* w) {
        if (why) *why = w;
        clear();
        return false;
    };
    ON_wString markW;
    const bool marked = g.GetUserString(kSketchKey, markW) && !markW.IsEmpty();
    if (requireMark && !marked) return fail("Not a Sketch object.");
    const auto mark = parseMark(marked ? utf8(markW) : std::string());
    auto vertexAt = [&](const ON_3dPoint& p) {
        const int v = findVertex(p);
        return v >= 0 ? v : newVertex(p);
    };
    auto ensureEdge = [&](int a, int b) {
        if (a == b) return -1;
        const int e = findEdge(a, b);
        return e >= 0 ? e : newEdgeRaw(a, b);
    };
    // Flags for the edges in written order.
    auto applyFlags = [&](const std::vector<std::vector<std::pair<int, int>>>& order, const std::string& prefix) {
        auto at = [&](int i) -> std::vector<std::pair<int, int>> { return i >= 0 && i < int(order.size()) ? order[size_t(i)] : std::vector<std::pair<int, int>>{}; };
        if (mark.count(prefix + "soft"))
            for (int i : splitInts(mark.at(prefix + "soft")))
                for (auto [a, b] : at(i))
                    if (int e = findEdge(a, b); e >= 0) m_e[size_t(e)].soft = true;
        if (mark.count(prefix + "hidden"))
            for (int i : splitInts(mark.at(prefix + "hidden")))
                for (auto [a, b] : at(i))
                    if (int e = findEdge(a, b); e >= 0) m_e[size_t(e)].hidden = true;
        if (mark.count(prefix + "arc"))
            for (auto [i, c] : splitPairs(mark.at(prefix + "arc")))
                for (auto [a, b] : at(i))
                    if (int e = findEdge(a, b); e >= 0) {
                        m_e[size_t(e)].curve = c;
                        m_nextCurve = std::max(m_nextCurve, c + 1);
                    }
    };
    // A curve's points if it is a polyline (or straight).
    auto polyPoints = [&](const ON_Curve& c, std::vector<ON_3dPoint>& pts) {
        pts.clear();
        ON_SimpleArray<ON_3dPoint> a;
        if (c.IsPolyline(&a) >= 2) {
            for (int i = 0; i < a.Count(); ++i) pts.push_back(a[i]);
            return true;
        }
        if (c.IsLinear(m_tol)) {
            pts = {c.PointAtStart(), c.PointAtEnd()};
            return true;
        }
        return false;
    };
    // Loose edges, each run of a polyline with its own written order.
    std::vector<std::vector<std::pair<int, int>>> wireOrder;
    std::set<std::pair<int, int>> wireSeen;
    auto addWire = [&](const std::vector<ON_3dPoint>& pts) {
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const int a = vertexAt(pts[i]), b = vertexAt(pts[i + 1]);
            if (a == b) continue;
            ensureEdge(a, b);
            if (wireSeen.insert(std::minmax(a, b)).second) wireOrder.push_back({{a, b}});
        }
    };

    if (const auto* b = ON_Brep::Cast(&g)) {
        std::vector<std::vector<std::pair<int, int>>> edgeOrder(size_t(b->m_E.Count()));
        // Each brep edge as model vertices along it.
        std::vector<std::vector<int>> edgeVerts(size_t(b->m_E.Count()));
        for (int ei = 0; ei < b->m_E.Count(); ++ei) {
            const ON_BrepEdge& E = b->m_E[ei];
            if (E.m_edge_index < 0) continue;
            std::vector<ON_3dPoint> pts;
            if (!polyPoints(E, pts)) return fail("An edge is curved: Sketch objects have straight edges only.");
            pts.front() = b->m_V[E.m_vi[0]].point;
            pts.back() = b->m_V[E.m_vi[1]].point;
            for (const auto& p : pts) {
                const int v = vertexAt(p);
                if (edgeVerts[size_t(ei)].empty() || edgeVerts[size_t(ei)].back() != v) edgeVerts[size_t(ei)].push_back(v);
            }
            for (size_t i = 0; i + 1 < edgeVerts[size_t(ei)].size(); ++i) {
                ensureEdge(edgeVerts[size_t(ei)][i], edgeVerts[size_t(ei)][i + 1]);
                edgeOrder[size_t(ei)].emplace_back(edgeVerts[size_t(ei)][i], edgeVerts[size_t(ei)][i + 1]);
            }
        }
        for (int fi = 0; fi < b->m_F.Count(); ++fi) {
            const ON_BrepFace& F = b->m_F[fi];
            ON_Plane pl;
            if (!F.SurfaceOf() || !F.SurfaceOf()->IsPlanar(&pl, m_tol)) return fail("A face is not planar: Sketch objects have planar faces only.");
            Face nf;
            // The plane IsPlanar gives may face either way: turned to the surface's own normal first.
            const ON_Interval du = F.SurfaceOf()->Domain(0), dv = F.SurfaceOf()->Domain(1);
            const ON_3dVector sn = F.SurfaceOf()->NormalAt(du.Mid(), dv.Mid());
            ON_3dVector z = pl.zaxis;
            if (sn.IsValid() && sn * z < 0) z = -z;
            nf.normal = F.m_bRev ? -z : z;
            const ON_Color pc = F.PerFaceColor();
            if (pc != ON_Color::UnsetColor) nf.color = pc;
            bool haveOuter = false;
            for (int k = 0; k < F.m_li.Count(); ++k) {
                const ON_BrepLoop& L = b->m_L[F.m_li[k]];
                std::vector<int> loop;
                for (int t = 0; t < L.m_ti.Count(); ++t) {
                    const ON_BrepTrim& T = b->m_T[L.m_ti[t]];
                    if (T.m_ei < 0) continue;
                    std::vector<int> along = edgeVerts[size_t(T.m_ei)];
                    if (T.m_bRev3d) std::reverse(along.begin(), along.end());
                    for (size_t i = 0; i + 1 < along.size(); ++i)
                        if (loop.empty() || loop.back() != along[i]) loop.push_back(along[i]);
                }
                while (loop.size() > 1 && loop.front() == loop.back()) loop.pop_back();
                if (loop.size() < 3) continue;
                if (L.m_type == ON_BrepLoop::outer && !haveOuter) {
                    nf.outer = std::move(loop);
                    haveOuter = true;
                } else {
                    nf.holes.push_back(std::move(loop));
                }
            }
            if (!haveOuter) return fail("A face has no outer loop.");
            orientFace(nf);
            m_f.push_back(std::move(nf));
        }
        // Loose edges: the last w curves, used by no edge.
        int w = mark.count("w") ? std::atoi(mark.at("w").c_str()) : 0;
        std::set<int> usedC3;
        for (int ei = 0; ei < b->m_E.Count(); ++ei) usedC3.insert(b->m_E[ei].m_c3i);
        w = std::min(w, b->m_C3.Count());
        for (int ci = b->m_C3.Count() - w; ci < b->m_C3.Count(); ++ci) {
            if (usedC3.count(ci) || !b->m_C3[ci]) continue;
            std::vector<ON_3dPoint> pts;
            if (polyPoints(*b->m_C3[ci], pts)) addWire(pts);
        }
        applyFlags(edgeOrder, "");
        applyFlags(wireOrder, "w");
        return true;
    }
    if (const auto* c = ON_Curve::Cast(&g)) {
        std::vector<ON_3dPoint> pts;
        if (!polyPoints(*c, pts)) return fail("The curve is not made of straight lines.");
        addWire(pts);
        applyFlags(wireOrder, "w");
        return edgeCount() > 0 ? true : fail("Nothing to read.");
    }
    return fail("Not a polysurface or polyline.");
}

// ---------------------------------------------------------------- document helpers

bool isSketchObject(const Object& o) { return o.geometry && SketchModel::isSketch(*o.geometry); }

std::optional<SketchModel> sketchModelOf(const Document& doc, std::uint64_t id)
{
    const Object* o = doc.find(id);
    if (!o || !isSketchObject(*o)) return std::nullopt;
    SketchModel m(doc.absoluteTolerance());
    if (!m.fromGeometry(*o->geometry)) return std::nullopt;
    return m;
}

std::vector<std::uint64_t> storeSketch(Document& doc, std::uint64_t id, const SketchModel& model)
{
    std::vector<std::uint64_t> ids;
    auto geoms = model.toGeometry();
    const Object* o = id ? doc.find(id) : nullptr;
    const int layer = o ? o->layer : -1;
    if (geoms.empty()) {
        if (o) doc.remove(id);
        return ids;
    }
    // A group stays a group (docs/commands/sketch_groups_paint.md).
    ON_wString group;
    if (o && o->geometry && o->geometry->GetUserString(kSketchGroupKey, group) && !group.IsEmpty())
        geoms[0]->SetUserString(kSketchGroupKey, group);
    if (o) {
        if (!doc.replace(id, *geoms[0])) return ids;
        ids.push_back(id);
    } else {
        const auto nid = doc.add(*geoms[0], layer);
        if (!nid) return ids;
        ids.push_back(nid);
    }
    for (size_t i = 1; i < geoms.size(); ++i)
        if (const auto nid = doc.add(*geoms[i], layer)) ids.push_back(nid);
    return ids;
}

std::vector<std::unique_ptr<ON_Curve>> sketchWireCurves(const ON_Geometry& g)
{
    std::vector<std::unique_ptr<ON_Curve>> out;
    if (!ON_Brep::Cast(&g) || !SketchModel::isSketch(g)) return out;
    SketchModel m;
    if (!m.fromGeometry(g)) return out;
    for (const auto& e : m.edges())
        if (e.alive && !e.soft && !e.hidden) out.push_back(std::make_unique<ON_LineCurve>(m.point(e.v[0]), m.point(e.v[1])));
    return out;
}

std::uint64_t sketchObjectAt(const Document& doc, const ON_3dPoint& p, std::uint64_t skip)
{
    const double tol = doc.absoluteTolerance();
    // While a group is edited, everything drawn goes into it (docs/commands/sketch_groups_paint.md).
    if (const std::uint64_t g = doc.sketchGroupEdit()) return g == skip ? 0 : g;
    for (const Object& o : doc.objects()) {
        if (o.id == skip || o.hidden || !isSketchObject(o) || isSketchGroup(o)) continue;  // groups keep to themselves
        ON_BoundingBox bb = o.geometry->BoundingBox();
        bb.m_min -= ON_3dVector(tol, tol, tol);
        bb.m_max += ON_3dVector(tol, tol, tol);
        if (!bb.IsPointIn(p)) continue;
        SketchModel m(tol);
        if (!m.fromGeometry(*o.geometry)) continue;
        if (m.findVertex(p) >= 0 || m.faceAt(p) >= 0) return o.id;
        for (const auto& e : m.edges())
            if (e.alive && segDistance(p, m.point(e.v[0]), m.point(e.v[1])) <= tol) return o.id;
    }
    return 0;
}

}  // namespace dn
